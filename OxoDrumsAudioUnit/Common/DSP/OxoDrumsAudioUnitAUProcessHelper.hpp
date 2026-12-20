//
//  OxoDrumsAudioUnitAUProcessHelper.hpp
//  OxoDrumsAudioUnit
//

#pragma once

#import <AudioToolbox/AudioToolbox.h>
#import <AVFoundation/AVFoundation.h>

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <vector>
#include "OxoDrumsAudioUnitDSPKernel.hpp"

//MARK:- Internal (in-process) MIDI from the step sequencer
//
// OXO DRUMS: the steps engine renders inside the same callback as the sampler
// and emits its events as MIDI-1 bytes at absolute sample times. They land in
// this queue, which the render loop merges with the host's event list, so a
// sequencer note reaches the sampler with the same sample accuracy as a note
// played live. Nothing goes out to the host (v1 = internal only).
//
// Render-thread only: no locks, no atomics. The storage is heap allocated and
// shared by every copy of the helper, so the pointer handed to Swift stays
// valid for the helper's whole life (same reason the kernel boxes its state).
struct OxoDrumsInternalMidiEvent {
    AUEventSampleTime sampleTime = 0;
    uint8_t status = 0;
    uint8_t data1 = 0;
    uint8_t data2 = 0;
};

struct OxoDrumsInternalMidiQueue {
    int32_t count = 0;
    int32_t capacity = 0;
    AUEventSampleTime bufferStart = 0;
    AUEventSampleTime bufferLastSample = 0;
    OxoDrumsInternalMidiEvent *events = nullptr;
};

// The two entry points below take the queue as an INTEGER ADDRESS, and the
// event storage is a heap pointer rather than an inline array. Both are Swift
// C++ interop constraints, not style: interop drops any member function whose
// return type it cannot represent (a pointer to a C++ struct, `void *`, or a
// struct holding a 1024-element C array), which silently hid the accessor.
// Free functions taking primitives always import, so the render block can fill
// the queue without touching `self`.

/// Call at the top of every render cycle, BEFORE rendering the steps engine:
/// drops last cycle's events and sets the window used to clamp late ones.
inline void OxoDrumsBeginInternalMidiBuffer(uintptr_t queueAddress,
                                            AUEventSampleTime bufferStartTime,
                                            AUAudioFrameCount frameCount) {
    auto *queue = reinterpret_cast<OxoDrumsInternalMidiQueue *>(queueAddress);
    if (queue == nullptr) {
        return;
    }
    queue->count = 0;
    queue->bufferStart = bufferStartTime;
    queue->bufferLastSample = bufferStartTime + AUEventSampleTime(frameCount > 0 ? frameCount - 1 : 0);
}

/// Appends one MIDI-1 channel-voice message. `sampleTime` is absolute; late and
/// "immediate" events (transport-stop flushes arrive as AUEventSampleTimeImmediate)
/// clamp into the current buffer. Free function so Swift can call it on the raw
/// queue address from inside the render block, without touching `self`.
inline void OxoDrumsQueueInternalMidiEvent(uintptr_t queueAddress,
                                           AUEventSampleTime sampleTime,
                                           uint8_t status,
                                           uint8_t data1,
                                           uint8_t data2) {
    auto *queue = reinterpret_cast<OxoDrumsInternalMidiQueue *>(queueAddress);
    if (queue == nullptr || queue->events == nullptr || queue->count >= queue->capacity) {
        return;
    }
    if (sampleTime < queue->bufferStart) {
        sampleTime = queue->bufferStart;
    }
    if (sampleTime > queue->bufferLastSample) {
        sampleTime = queue->bufferLastSample;
    }
    OxoDrumsInternalMidiEvent &event = queue->events[queue->count];
    event.sampleTime = sampleTime;
    event.status = status;
    event.data1 = data1;
    event.data2 = data2;
    queue->count += 1;
}

//MARK:- Multi-bus render cycle
//
// INDIVIDUAL OUTPUTS: the AU publishes MASTER + 5 individual stereo buses, and
// the host calls the render block ONCE PER BUS with the same timestamp. The
// sequencer stage, the host MIDI list and the sampler mix must run exactly once
// per cycle, so the first pull renders every bus into scratch memory and the
// remaining pulls only copy their bus out.
struct OxoDrumsRenderCycle {
    AUEventSampleTime sampleTime = -1;
    AUAudioFrameCount frameCount = 0;
    int32_t rendered = 0;
    /// Buses already served in this cycle, bit per bus number.
    int32_t servedBuses = 0;
};

/// Shared decision: is THIS pull the one that renders the cycle? A new cycle is
/// a changed (timestamp, frameCount) — or the same one asking AGAIN for a bus it
/// was already served, which is how a host that reuses timestamps (offline
/// bounces have been seen doing it) looks from in here. Deliberately NOT keyed
/// on "bus 0 arrived": buses may be pulled in any order, and re-rendering
/// mid-cycle would consume the MIDI list and advance the sequencer twice.
/// `commit` false = pure query (the Swift wrapper asks before its sequencer
/// stage), true = the renderer taking the cycle.
inline bool OxoDrumsRenderCycleTakes(OxoDrumsRenderCycle *cycle,
                                     AUEventSampleTime sampleTime,
                                     AUAudioFrameCount frameCount,
                                     int64_t outputBusNumber,
                                     bool commit) {
    if (cycle == nullptr) {
        return true;
    }
    const int32_t busBit = (outputBusNumber >= 0 && outputBusNumber < 31)
        ? (int32_t)(1 << outputBusNumber)
        : 0;
    const bool newCycle = sampleTime != cycle->sampleTime ||
                          frameCount != cycle->frameCount ||
                          (cycle->servedBuses & busBit) != 0;
    if (!commit) {
        return newCycle || cycle->rendered == 0;
    }
    if (newCycle) {
        cycle->sampleTime = sampleTime;
        cycle->frameCount = frameCount;
        cycle->rendered = 0;
        cycle->servedBuses = 0;
    }
    cycle->servedBuses |= busBit;
    return cycle->rendered == 0;
}

/// Swift-facing query (integer address, same interop reason as the MIDI queue
/// above: the render block must not touch `self`). Does not mutate: the render
/// block that follows makes the same call with commit.
inline bool OxoDrumsRenderCycleNeedsRender(uintptr_t cycleAddress,
                                           AUEventSampleTime sampleTime,
                                           AUAudioFrameCount frameCount,
                                           int64_t outputBusNumber) {
    return OxoDrumsRenderCycleTakes(reinterpret_cast<OxoDrumsRenderCycle *>(cycleAddress),
                                    sampleTime, frameCount, outputBusNumber, false);
}

//MARK:- AUProcessHelper Utility Class
class AUProcessHelper
{
public:
    AUProcessHelper(OxoDrumsAudioUnitDSPKernel& kernel)
    : mKernel{kernel}
    , mInternalMidi{std::make_shared<InternalMidiStorage>()}
    {
        // Worst case is a 6-track chord flush; 1024 is the VST3 adapter's budget.
        mInternalMidi->events.resize(1024);
        mInternalMidi->queue.events = mInternalMidi->events.data();
        mInternalMidi->queue.capacity = (int32_t)mInternalMidi->events.size();
    }
    
    ~AUProcessHelper()
    {
        if (mPullBufferList) {
            free(mPullBufferList);
        }
    }
    
    void setChannelCount(UInt32 inputChannelCount, UInt32 outputChannelCount)
    {
        mInputBuffers.resize(inputChannelCount);
        mOutputBuffers.resize(outputChannelCount);
    }

    /// Scratch memory for every published output bus (MASTER first): the cycle
    /// renders into it, each bus pull copies its slice out. Also sizes the
    /// flattened pointer list the kernel takes (see its process() comment).
    void allocateOutputBuffers(UInt32 channelCountPerBus, UInt32 busCount, UInt32 maxFrames)
    {
        // Counts live in the SHARED storage next to the buffers they describe:
        // the render block captures whichever copy of the helper it was made
        // from, and only the shared box is guaranteed to be the one Swift's
        // allocate call touched (same reason as the MIDI queue).
        mInternalMidi->outputBusCount = busCount;
        mInternalMidi->outputChannelsPerBus = channelCountPerBus;
        mInternalMidi->outputScratch.assign((size_t)(busCount * channelCountPerBus),
                                            std::vector<float>());
        for (auto& channelData : mInternalMidi->outputScratch) {
            channelData.assign(maxFrames, 0.f);
        }
        mOutputBuffers.resize((size_t)(busCount * channelCountPerBus));
    }
    
    void allocateInputBuffers(UInt32 channelCount, UInt32 maxFrames)
    {
        mInputData.resize(channelCount);
        for (auto& channelData : mInputData) {
            channelData.assign(maxFrames, 0.f);
        }
        if (mPullBufferList) {
            free(mPullBufferList);
            mPullBufferList = nullptr;
        }
        if (channelCount > 0) {
            mPullBufferList = (AudioBufferList*)calloc(1, sizeof(AudioBufferList) + (channelCount - 1) * sizeof(AudioBuffer));
        }
    }

    /// Address of this instance's sequencer event queue, for the two free
    /// functions above (see the note there for why it is not a pointer).
    uintptr_t internalMidiQueueAddress() { return reinterpret_cast<uintptr_t>(&mInternalMidi->queue); }

    /// Address of this instance's render-cycle state, for the Swift-facing
    /// OxoDrumsRenderCycleNeedsRender query.
    uintptr_t renderCycleAddress() { return reinterpret_cast<uintptr_t>(&mInternalMidi->cycle); }

    /**
     This function handles the event list processing and rendering loop for you.
     Call it inside your internalRenderBlock.
     */
    void processWithEvents(AudioTimeStamp const *timestamp, AUAudioFrameCount frameCount, AURenderEvent const *events) {
        // The scratch memory is the source of truth for how many output
        // channels exist (it is shared; this pointer list is not).
        if (mOutputBuffers.size() != mInternalMidi->outputScratch.size()) {
            mOutputBuffers.resize(mInternalMidi->outputScratch.size());
        }
        if (mOutputBuffers.empty()) {
            return;
        }

        AUEventSampleTime now = AUEventSampleTime(timestamp->mSampleTime);
        AUAudioFrameCount framesRemaining = frameCount;
        AURenderEvent const *nextEvent = events; // events is a linked list, at the beginning, the nextEvent is the first event
        // Emission order is meaningful (a note-off precedes the note-on that
        // replaces it at the same sample), so keep it stable.
        OxoDrumsInternalMidiEvent *const internalEvents = mInternalMidi->queue.events;
        int32_t const internalEventCount = mInternalMidi->queue.count;
        std::stable_sort(internalEvents, internalEvents + internalEventCount,
                         [](const OxoDrumsInternalMidiEvent& a, const OxoDrumsInternalMidiEvent& b) {
                             return a.sampleTime < b.sampleTime;
                         });
        int32_t nextInternalEvent = 0;
        
        // Renders into the per-bus scratch memory, never straight into the
        // host's buffer list: the cycle produces ALL output buses at once and
        // each bus pull copies its own slice out (see OxoDrumsRenderCycle).
        auto callProcess = [this] (AUEventSampleTime now, AUAudioFrameCount frameCount, AUAudioFrameCount const frameOffset) {
            for (int channel = 0; channel < mInputBuffers.size(); ++channel) {
                mInputBuffers[channel] = mInputData[channel].data() + frameOffset;
            }
            auto& scratch = mInternalMidi->outputScratch;
            for (size_t channel = 0; channel < mOutputBuffers.size(); ++channel) {
                mOutputBuffers[channel] = scratch[channel].data() + frameOffset;
            }
            
            mKernel.process(mInputBuffers, mOutputBuffers, now, frameCount);
        };
        
        while (framesRemaining > 0) {
            bool const hasInternal = nextInternalEvent < internalEventCount;

            // If there are no more events, we can process the entire remaining segment and exit.
            if (nextEvent == nullptr && !hasInternal) {
                AUAudioFrameCount const frameOffset = frameCount - framesRemaining;
                callProcess(now, framesRemaining, frameOffset);
                return;
            }
            
            // **** start late events late.
            auto timeZero = AUEventSampleTime(0);
            // Next event time across both streams (host list + sequencer).
            AUEventSampleTime headEventTime = hasInternal ? internalEvents[nextInternalEvent].sampleTime
                                                          : AUEventSampleTime(0);
            if (nextEvent != nullptr) {
                AUEventSampleTime const hostEventTime = nextEvent->head.eventSampleTime;
                headEventTime = hasInternal ? std::min(headEventTime, hostEventTime) : hostEventTime;
            }
            AUAudioFrameCount framesThisSegment = AUAudioFrameCount(std::max(timeZero, headEventTime - now));
            
            // Compute everything before the next event.
            if (framesThisSegment > 0) {
                AUAudioFrameCount const frameOffset = frameCount - framesRemaining;
                callProcess(now, framesThisSegment, frameOffset);
                
                // Advance frames.
                framesRemaining -= framesThisSegment;
                
                // Advance time.
                now += AUEventSampleTime(framesThisSegment);
            }
            
            // Host events first at an equal sample time: live playing wins the
            // voice, the sequencer takes what is left.
            if (nextEvent != nullptr && nextEvent->head.eventSampleTime <= now) {
                nextEvent = performAllSimultaneousEvents(now, nextEvent);
            }
            nextInternalEvent = performAllSimultaneousInternalEvents(now, nextInternalEvent);
        }
    }

    /// Applies every collected sequencer event due at or before `now`.
    int32_t performAllSimultaneousInternalEvents(AUEventSampleTime now, int32_t index) {
        OxoDrumsInternalMidiEvent const *const events = mInternalMidi->queue.events;
        while (index < mInternalMidi->queue.count && events[index].sampleTime <= now) {
            handleOneInternalEvent(events[index]);
            ++index;
        }
        return index;
    }

    /// The kernel speaks MIDI-2 universal messages (same entry point the host
    /// MIDI path uses), so the routing/velocity code stays single sourced there.
    /// Mirrors the VST3 adapter's dispatchEvent.
    void handleOneInternalEvent(OxoDrumsInternalMidiEvent const& event) {
        MIDIUniversalMessage message{};
        message.type = kMIDIMessageTypeChannelVoice2;
        message.channelVoice2.channel = (uint8_t)(event.status & 0x0F);
        uint8_t const kind = (uint8_t)(event.status & 0xF0);
        switch (kind) {
            case 0x90: {
                if (event.data2 == 0) {
                    message.channelVoice2.status = kMIDICVStatusNoteOff;
                    message.channelVoice2.note.number = event.data1;
                    message.channelVoice2.note.velocity = 0;
                    break;
                }
                message.channelVoice2.status = kMIDICVStatusNoteOn;
                message.channelVoice2.note.number = event.data1;
                message.channelVoice2.note.velocity = velocity16FromMidi1(event.data2);
                break;
            }
            case 0x80: {
                message.channelVoice2.status = kMIDICVStatusNoteOff;
                message.channelVoice2.note.number = event.data1;
                message.channelVoice2.note.velocity = velocity16FromMidi1(event.data2);
                break;
            }
            case 0xB0: {
                if (OxoDrumsAudioUnitDSPKernel::isInternalControlTarget(event.data1)) {
                    int32_t controlValue = 0;
                    if (OxoDrumsAudioUnitDSPKernel::decodeInternalControlValue(event.data1, event.data2, controlValue)) {
                        mKernel.setControlModulation((int32_t)(event.status & 0x0F),
                                                     (int32_t)OxoDrumsAudioUnitDSPKernel::internalControlTargetCode(event.data1),
                                                     controlValue);
                    }
                    break;
                }
                message.channelVoice2.status = kMIDICVStatusControlChange;
                message.channelVoice2.controlChange.index = event.data1;
                message.channelVoice2.controlChange.data = (uint32_t)(event.data2 & 0x7F) << 25;
                break;
            }
            default:
                return;
        }
        // Internal sequencer stream must never be capture-remapped: only
        // EXTERNAL host MIDI-IN follows "MIDI to current slot".
        mKernel.handleMIDI2VoiceMessage(message, false);
    }

    static uint16_t velocity16FromMidi1(uint8_t velocity) {
        if (velocity == 0) {
            return 0;
        }
        return (uint16_t)((uint32_t)velocity * 65535u / 127u);
    }
    
    /// Dispatches the run of host events due at or before `now` in TWO
    /// passes — controls (CC, pitch bend, parameters) first, then notes — so
    /// a CC on the same sample as its note is applied before the note reads
    /// ATTACK / play points / wave (EngineCore/MidiEventOrder.hpp). Within a
    /// pass the host's order is kept.
    AURenderEvent const * performAllSimultaneousEvents(AUEventSampleTime now, AURenderEvent const *event) {
        AURenderEvent const *const first = event;
        for (oxo::sampler::MidiDispatchClass const pass :
             {oxo::sampler::MidiDispatchClass::Control, oxo::sampler::MidiDispatchClass::Note}) {
            event = first;
            do {
                mKernel.handleOneEvent(now, event, pass);
                event = event->head.next;
                // While event is not null and is simultaneous (or late).
            } while (event && event->head.eventSampleTime <= now);
        }
        return event;
    }
	
	// Block which subclassers must provide to implement rendering.
	AUInternalRenderBlock internalRenderBlock() {
		/*
		 Capture in locals to avoid ObjC member lookups. If "self" is captured in
		 render, we're doing it wrong.
		 */
		return ^AUAudioUnitStatus(AudioUnitRenderActionFlags 				*actionFlags,
								  const AudioTimeStamp       				*timestamp,
								  AUAudioFrameCount           				frameCount,
								  NSInteger                   				outputBusNumber,
								  AudioBufferList            				*outputData,
								  const AURenderEvent        				*realtimeEventListHead,
								  AURenderPullInputBlock __unsafe_unretained pullInputBlock) {
			
			if (frameCount > mKernel.maximumFramesToRender()) {
				return kAudioUnitErr_TooManyFramesToProcess;
			}

			// One render per CYCLE, not per bus pull (see OxoDrumsRenderCycle);
			// the sequencer stage in the Swift wrapper is gated on the same
			// predicate, so it also runs exactly once.
			if (OxoDrumsRenderCycleTakes(&mInternalMidi->cycle,
										 AUEventSampleTime(timestamp->mSampleTime),
										 frameCount, (int64_t)outputBusNumber, true)) {
				pullInput(pullInputBlock, timestamp, frameCount);
				processWithEvents(timestamp, frameCount, realtimeEventListHead);
				mInternalMidi->cycle.rendered = 1;
			}

			/*
			 Important:
			 If the caller passed non-null output pointers (outputData->mBuffers[x].mData), use those.
			 
			 If the caller passed null output buffer pointers, hand back the
			 Audio Unit's own memory instead — which is exactly what the bus
			 scratch buffers are, and they stay valid until the next render or
			 deallocateRenderResources.
			 */
			publishBus(outputData, outputBusNumber, frameCount);
			
			return noErr;
		};
		
	}
private:
    /// Hands one output bus of the rendered cycle to the host: copies into the
    /// host's buffers, or points them at our scratch when the host passed null
    /// pointers. A bus we did not render (host asking for more than we
    /// published) is silence, never stale audio.
    void publishBus(AudioBufferList* outBufferList, NSInteger outputBusNumber, AUAudioFrameCount frameCount)
    {
        if (outBufferList == nullptr) {
            return;
        }
        auto& scratch = mInternalMidi->outputScratch;
        UInt32 const channelsPerBus = mInternalMidi->outputChannelsPerBus;
        size_t const base = (size_t)outputBusNumber * (size_t)channelsPerBus;
        for (UInt32 channel = 0; channel < outBufferList->mNumberBuffers; ++channel) {
            AudioBuffer& buffer = outBufferList->mBuffers[channel];
            size_t const source = base + channel;
            if (outputBusNumber < 0 || (UInt32)outputBusNumber >= mInternalMidi->outputBusCount ||
                source >= scratch.size() || channel >= channelsPerBus) {
                if (buffer.mData != nullptr) {
                    std::fill_n((float*)buffer.mData, frameCount, 0.f);
                }
                continue;
            }
            float* rendered = scratch[source].data();
            if (buffer.mData == nullptr) {
                buffer.mData = rendered;
                buffer.mDataByteSize = frameCount * sizeof(float);
                continue;
            }
            if ((float*)buffer.mData != rendered) {
                std::copy_n(rendered, frameCount, (float*)buffer.mData);
            }
        }
    }

    void pullInput(AURenderPullInputBlock __unsafe_unretained pullInputBlock, AudioTimeStamp const* timestamp, AUAudioFrameCount frameCount)
    {
        UInt32 const channelCount = (UInt32)mInputData.size();
        bool pulled = false;
        
        if (pullInputBlock != nullptr && mPullBufferList != nullptr && channelCount > 0) {
            mPullBufferList->mNumberBuffers = channelCount;
            for (UInt32 channel = 0; channel < channelCount; ++channel) {
                mPullBufferList->mBuffers[channel].mNumberChannels = 1;
                mPullBufferList->mBuffers[channel].mDataByteSize = frameCount * sizeof(float);
                mPullBufferList->mBuffers[channel].mData = mInputData[channel].data();
            }
            
            AudioUnitRenderActionFlags pullFlags = 0;
            AUAudioUnitStatus err = pullInputBlock(&pullFlags, timestamp, frameCount, 0, mPullBufferList);
            pulled = (err == noErr);
            
            if (pulled) {
                // The host may render into its own memory and only update the mData pointers.
                for (UInt32 channel = 0; channel < channelCount; ++channel) {
                    float const* pulledData = (float const*)mPullBufferList->mBuffers[channel].mData;
                    if (pulledData != mInputData[channel].data()) {
                        std::copy_n(pulledData, frameCount, mInputData[channel].data());
                    }
                }
            }
        }
        
        if (!pulled) {
            for (auto& channelData : mInputData) {
                std::fill_n(channelData.data(), frameCount, 0.f);
            }
        }
    }
    
    /// Heap allocated and shared by every copy of the helper, so the pointers
    /// handed to Swift (and the memory the host may keep reading) stay valid
    /// for the helper's whole life (same reason the kernel boxes its state).
    struct InternalMidiStorage {
        OxoDrumsInternalMidiQueue queue;
        std::vector<OxoDrumsInternalMidiEvent> events;
        OxoDrumsRenderCycle cycle;
        /// One entry per output CHANNEL, buses in order: [masterL, masterR,
        /// out1L, out1R, ...]. The kernel writes them, publishBus copies out.
        std::vector<std::vector<float>> outputScratch;
        UInt32 outputBusCount = 0;
        UInt32 outputChannelsPerBus = 0;
    };

    OxoDrumsAudioUnitDSPKernel& mKernel;
    std::shared_ptr<InternalMidiStorage> mInternalMidi;
    std::vector<float const*> mInputBuffers;
    std::vector<float*> mOutputBuffers;
    std::vector<std::vector<float>> mInputData;
    AudioBufferList* mPullBufferList = nullptr;
};
