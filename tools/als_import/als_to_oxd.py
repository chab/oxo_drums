#!/usr/bin/env python3
"""Ableton Live set (.als) -> Oxo Drums preset (.oxd), consolidated form.

Track 1 = the set's first Drum Rack: its pads (Simpler chains, by note:
36 = pad 1 .. 51 = pad 16) and its Session clips -> patterns 1.. (clip slot
order). Off-grid notes -> nearest 1/16 step + SHIFT (hundredths of a step,
+-90), muted notes (IsEnabled false) dropped, velocity rounded, note length
-> gate length (+ LENGTH % on ENV pads). Simpler: sample gain + chain fader
-> LEVEL (relative: the loudest Simpler volume = 0 dB), Vol<Vel -> VEL>LEVEL,
LP / HP filter -> LPF / HPF, Classic mode with an audible envelope -> ENV
(ADSR through our knob laws), else ONE-SHOT. Tracks 2.. = the audio tracks
(up to 3), each clip's loop as one pad hit on step 1 of a pattern that long.
Track levels 0 dB, master -6 dB, swing OFF (the groove is in the notes).

Writes <out>/<name>.oxd + <out>/<name>.samples/ (copies of the audio, the
document refs them as $PRESET/...): what the plugin's "Consolidate samples"
save writes, so tools/packs/prepare_pack.py takes it from there. The plugin
computes the sample hashes at load; re-save to write them.

Usage: als_to_oxd.py <set.als | folder>... [--name NAME] [--out DIR] [--force]
  A folder = every .als under it except Live's Backup copies; NAME = the
  set's project's parent folder ("Kit 29") unless --name (one set only).
"""

import argparse
import gzip
import json
import math
import shutil
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

LIBRARY = Path.home() / "Music/Oxo Music/Oxo Drums"
FIRST_NOTE = 36
STEPS = 128  # Oxo Drums' pattern length (kStepCount)
SHIFT_MAX = 90

notes = []


def note(text):
    notes.append(text)


def val(e, path, default=None):
    n = e.find(path)
    return default if n is None or n.get("Value") is None else n.get("Value")


def fval(e, path, default=0.0):
    v = val(e, path)
    return default if v is None else float(v)


def db(amplitude):
    return 20 * math.log10(amplitude) if amplitude > 0 else -96.0


def sample_file(set_path, sample_ref):
    rel = val(sample_ref, "FileRef/RelativePath")
    absolute = val(sample_ref, "FileRef/Path")
    for p in ([set_path.parent / rel] if rel else []) + ([Path(absolute)] if absolute else []):
        if p.is_file():
            return p
    # Projects move: same name under the project's Samples tree.
    name = Path(rel or absolute or "").name
    hits = list(set_path.parent.rglob(name)) if name else []
    return hits[0] if hits else None


def knob_for_seconds(seconds, lo, hi):
    if seconds <= 0:
        return 0
    return max(1, min(100, int(round(100 * math.log(seconds / lo) / math.log(hi / lo))))) if seconds > lo else 1


def attack_knob(seconds):
    if seconds < 0.0005:
        return 0
    knee = 0.025 * (10.0 / 0.025) ** 0.5
    if seconds >= knee:
        return knob_for_seconds(seconds, 0.025, 10.0)
    return max(1, int(round(50 * math.log(max(seconds, 0.005) / 0.005) / math.log(knee / 0.005))))


def lane(values, default, last_step):
    last = max((i for i, v in enumerate(values) if v != default), default=-1)
    return None if last < 0 else {"last_step": last_step, "steps": values[: last + 1]}


def drum_pad(set_path, branch, copy):
    name = val(branch, "Name/EffectiveName", "")
    devices = branch.find("DeviceChain/MidiToAudioDeviceChain/Devices")
    simplers = [d for d in devices if d.tag == "OriginalSimpler"] if devices is not None else []
    others = [d.tag for d in devices if d.tag != "OriginalSimpler"] if devices is not None else []
    if others:
        note(f"pad '{name}': devices ignored: {', '.join(others)}")
    if not simplers:
        note(f"pad '{name}': no Simpler, empty")
        return None, None
    s = simplers[0]
    parts = list(s.iter("MultiSamplePart"))
    if len(parts) > 1:
        note(f"pad '{name}': {len(parts)} sample parts, first kept")
    part = parts[0]
    path = sample_file(set_path, part.find("SampleRef"))
    if path is None:
        note(f"pad '{name}': sample not found ({val(part, 'SampleRef/FileRef/RelativePath')})")
        return None, None
    frames = int(val(part, "SampleRef/DefaultDuration", "0"))
    start = int(float(val(part, "SampleStart", "0")))
    end = int(float(val(part, "SampleEnd", str(frames - 1)))) + 1
    mode = val(s, "Globals/PlaybackMode", "1")
    if mode == "2":
        note(f"pad '{name}': Simpler in SLICE mode, whole sample kept")
    if val(s, "Player/LoopModulators/LoopOn/Manual") == "true":
        note(f"pad '{name}': Simpler loop ON, not imported")
    transpose = int(round(fval(s, "Pitch/TransposeKey/Manual")))
    fine = int(round(fval(s, "Pitch/TransposeFine/Manual") + fval(part, "Detune")))
    slot = {
        "sample_path": f"$PRESET/{copy(path)}",
        "source_file_name": path.name,
        "display_file_name": path.stem,
        "sample_length_smpl": frames,
        "sample_start_smpl": max(0, min(start, frames - 1)),
        "sample_end_smpl": max(1, min(end, frames)),
        "one_shot": True,
        "vel_to_level": int(round(fval(s, "VolumeAndPan/VolumeVelScale/Manual") * 100)),
        "output_pan": int(round(50 + 50 * max(-1, min(1, fval(s, "VolumeAndPan/Panorama/Manual")
                                                        + fval(branch, "MixerDevice/Panorama/Manual")
                                                        + fval(part, "Panorama"))))),
        "octave": max(-3, min(3, int(transpose / 12))),
        "coarse": transpose - 12 * int(transpose / 12),
        "fine": max(-50, min(50, fine)),
        "choke_group": int(val(branch, "BranchInfo/ChokeGroup", "0")),
    }
    if val(s, "Filter/IsOn/Manual") == "true":
        f = s.find("Filter/Slot/Value")
        f = f[0] if f is not None and len(f) else None
        ftype = val(f, "Type/Manual", "0") if f is not None else "?"
        hz = fval(f, "Freq/Manual", 22000) if f is not None else 22000
        res = fval(f, "Res/Manual", 0) if f is not None else 0
        if ftype == "0" and hz < 15000:
            slot["filter_bypass"] = False
            slot["filter_lpf_pm"] = max(0, min(1000, int(round(1000 * math.log(hz / 20) / math.log(1000)))))
            slot["filter_lpf_reso"] = max(0, min(100, int(round(res * 40))))
            note(f"pad '{name}': LP {hz:.0f} Hz res {res:.2f} -> LPF {slot['filter_lpf_pm'] / 10:g} (24 dB ladder, check by ear)")
        elif ftype == "1" and hz > 25:
            slot["filter_bypass"] = False
            slot["filter_hpf"] = max(0, min(100, int(round(100 * math.log(hz / 20) / math.log(400)))))
            note(f"pad '{name}': HP {hz:.0f} Hz -> HPF {slot['filter_hpf']}")
        elif ftype not in ("0", "1"):
            note(f"pad '{name}': Simpler filter type {ftype} not imported")
    if mode == "0":
        env = "VolumeAndPan/Envelope/"
        a_s = fval(s, env + "AttackTime/Manual") / 1000
        d_s = fval(s, env + "DecayTime/Manual", 300) / 1000
        sus = fval(s, env + "SustainLevel/Manual", 1)
        r_s = fval(s, env + "ReleaseTime/Manual", 60000) / 1000
        sample_s = (slot["sample_end_smpl"] - slot["sample_start_smpl"]) / float(val(part, "SampleRef/DefaultSampleRate", "44100"))
        # Audible = a soft attack, a sustain dip, or a release that cuts the sample after a 1/16 note.
        if a_s >= 0.002 or sus < 0.99 or r_s < sample_s:
            slot.update({"one_shot": False, "env1_attack": attack_knob(a_s),
                         "env1_decay": knob_for_seconds(d_s, 0.025, 10.0),
                         "env1_sustain": max(0, min(100, int(round(sus * 100)))),
                         "env1_release": knob_for_seconds(r_s, 0.002, 8.0)})
            note(f"pad '{name}': Classic A {a_s * 1000:.0f} ms D {d_s * 1000:.0f} ms S {sus:.2f} R {r_s * 1000:.0f} ms -> ENV")
    if val(s, "Player/Reverse/Manual") == "true":
        slot["sample_start_pm"], slot["sample_end_pm"] = 1000, 0
    # dB: Simpler volume (the track's level, common), sample gain + chain fader (the pad's).
    simpler_db = fval(s, "VolumeAndPan/Volume/Manual")
    pad_db = db(float(val(part, "Volume", "1"))) + db(fval(branch, "MixerDevice/Volume/Manual", 1.0))
    return {"name": name, "slot": slot}, (simpler_db, pad_db)


def pattern_from_clip(clip, pad_of_note, name_of_pad, env_pads):
    loop_start = fval(clip, "Loop/LoopStart")
    loop_end = fval(clip, "Loop/LoopEnd", 16.0)
    length = loop_end - loop_start
    # The pattern's last step = the loop's 16ths (1/16, at most STEPS).
    clip_steps = max(1, min(STEPS, int(round(length * 4))))
    if abs(length * 4 - clip_steps) > 1e-6:
        note(f"clip '{val(clip, 'Name')}': loop {length:g} beats, pattern of {clip_steps} steps "
             f"(1/16, {STEPS} steps = {STEPS // 4} beats at most)")
    if val(clip, "GrooveSettings/GrooveId", "-1") != "-1":
        note(f"clip '{val(clip, 'Name')}': a groove is ASSIGNED (not baked in): not applied")
    pads = [dict() for _ in range(16)]
    muted = collisions = 0
    gap = 0.0
    for kt in clip.iter("KeyTrack"):
        key = int(val(kt, "MidiKey"))
        pad = pad_of_note.get(key)
        events = list(kt.iter("MidiNoteEvent"))
        if pad is None:
            if events:
                note(f"clip '{val(clip, 'Name')}': {len(events)} notes on key {key} (no pad) dropped")
            continue
        gate, vel, shift, length = [0] * STEPS, [100] * STEPS, [0] * STEPS, [75] * STEPS
        for n in events:
            if n.get("IsEnabled") == "false":
                muted += 1
                continue
            if float(n.get("Probability", "1")) < 1:
                note(f"pad '{name_of_pad[pad]}': note probability ignored")
            t = (float(n.get("Time")) - loop_start) * 4
            if t < -0.5 or t >= clip_steps - 0.5 + 1e-9:
                if t < clip_steps:
                    note(f"pad '{name_of_pad[pad]}': note at step {t:.2f} outside the loop dropped")
                continue
            step = int(math.floor(t + 0.5)) % clip_steps
            sh = int(round((t - round(t)) * 100))
            if abs(sh) > SHIFT_MAX:
                sh = max(-SHIFT_MAX, min(SHIFT_MAX, sh))
            v = max(1, min(127, int(round(float(n.get("Velocity"))))))
            if gate[step]:
                collisions += 1
                gap = max(gap, abs(t - (step + shift[step] / 100)))
                if v <= vel[step]:
                    continue
            steps = float(n.get("Duration")) * 4
            gate[step] = max(1, min(clip_steps, math.ceil(steps - 0.02)))
            length[step] = max(1, min(100, int(round((steps - (gate[step] - 1)) * 100))))
            vel[step], shift[step] = v, sh
        if pad not in env_pads:
            length = [75] * STEPS
        else:
            length = [l if g else 75 for g, l in zip(gate, length)]
        lanes = {k: l for k, l in (("gate", lane(gate, 0, clip_steps)), ("velocity", lane(vel, 100, clip_steps)),
                                   ("length", lane(length, 75, clip_steps)), ("shift", lane(shift, 0, clip_steps))) if l}
        if "gate" in lanes:
            pads[pad] = lanes
    if muted:
        note(f"clip '{val(clip, 'Name')}': {muted} muted notes dropped")
    if collisions:
        note(f"clip '{val(clip, 'Name')}': {collisions} doubled notes (<= {gap:.2f} step apart), the louder kept")
    return {"name": val(clip, "Name", ""), "resolution": 16, "direction": 0, "pads": pads}


def uses_sends(track):
    return any(fval(h, "Send/Manual") > 0.001 for h in track.iter("TrackSendHolder")
               if h in list(track.find("DeviceChain/Mixer/Sends")))


def session_clips(track, tag):
    slots = track.find("DeviceChain/MainSequencer/ClipSlotList")
    out = []
    for i, cs in enumerate(slots if slots is not None else []):
        c = cs.find(f"ClipSlot/Value/{tag}")
        if c is not None:
            out.append((i, c))
    return out


def audio_engine(set_path, root, track, index, copy):
    tname = val(track, "Name/EffectiveName", "Audio")
    _, clip = session_clips(track, "AudioClip")[0]
    if len(session_clips(track, "AudioClip")) > 1:
        note(f"audio '{tname}': {len(session_clips(track, 'AudioClip'))} clips, first kept")
    devices = track.find("DeviceChain/DeviceChain/Devices")
    if devices is not None and len(devices):
        note(f"audio '{tname}': track effects ignored: {', '.join(d.tag for d in devices)}")
    if uses_sends(track):
        note(f"audio '{tname}': uses its sends (Reverb / Delay): not imported")
    path = sample_file(set_path, clip.find("SampleRef"))
    if path is None:
        note(f"audio '{tname}': file not found")
        return None
    clip_gain = db(fval(clip, "SampleVolume", 1.0))
    if clip_gain < -0.5:
        note(f"audio '{tname}': clip gain {clip_gain:.1f} dB dropped (track at 0 dB)")
    frames = int(val(clip, "SampleRef/DefaultDuration", "0"))
    sr = float(val(clip, "SampleRef/DefaultSampleRate", "44100"))
    tempo = fval(root, "LiveSet/MainTrack/DeviceChain/Mixer/Tempo/Manual", 120)
    loop_start, loop_end = fval(clip, "Loop/LoopStart"), fval(clip, "Loop/LoopEnd")
    beats = loop_end - loop_start
    # The clip's beats -> file seconds (first and last warp markers); 1:1 = the file is at the set's tempo.
    marks = [(float(w.get("SecTime")), float(w.get("BeatTime"))) for w in clip.iter("WarpMarker")]
    warped = val(clip, "IsWarped") == "true" and len(marks) >= 2
    sec_per_beat = (marks[-1][0] - marks[0][0]) / (marks[-1][1] - marks[0][1]) if warped else 60 / tempo
    if abs(sec_per_beat - 60 / tempo) > 0.001:
        note(f"audio '{tname}': WARPED from {60 / sec_per_beat:.1f} BPM to {tempo:g}: plays at its own tempo, "
             "consolidate the clip in Live (Cmd+J) and re-run")
    start = max(0, min(frames - 1, int(round((loop_start * sec_per_beat - (marks[0][0] - marks[0][1] * sec_per_beat if warped else 0)) * sr))))
    end = max(start + 1, min(frames, int(round(start + beats * 60 / tempo * sr))))
    steps = int(round(beats * 4))
    if steps <= STEPS:
        resolution, last = 16, max(1, steps)
    elif steps <= 2 * STEPS:
        resolution, last = 8, max(1, steps // 2)
    else:
        resolution, last = 4, min(STEPS, steps // 4)
    if (resolution == 16 and steps != last) or (resolution == 8 and steps != 2 * last) or (resolution == 4 and steps != 4 * last):
        note(f"audio '{tname}': loop of {beats:g} beats does not fit a {STEPS}-step pattern exactly")
    pad = {"name": path.stem, "slot": {
        "sample_path": f"$PRESET/{copy(path)}", "source_file_name": path.name,
        "display_file_name": path.stem, "sample_length_smpl": frames,
        "sample_start_smpl": start, "sample_end_smpl": end, "one_shot": True,
        "output_level": 100}}
    return {
        "name": tname, "midi_channel": index + 1, "level_db": 0,
        "current_pattern": 0, "kit": {"name": tname, "pads": [pad]},
        "patterns": [{"name": val(clip, "Name", ""), "resolution": resolution, "direction": 0,
                      "pads": [{"gate": {"last_step": last, "steps": [1]}}]}],
    }


def convert(set_path, name, out, force):
    notes.clear()
    root = ET.fromstring(gzip.open(set_path).read())
    tracks = root.find("LiveSet/Tracks")
    out_doc = out / f"{name}.oxd"
    samples = out / f"{name}.samples"
    if (out_doc.exists() or samples.exists()) and not force:
        print(f"SKIP {name}: {out_doc} or its .samples exists (--force to overwrite)")
        return False
    drum_track = next((t for t in tracks if t.tag == "MidiTrack" and t.find(".//DrumGroupDevice") is not None), None)
    if drum_track is None:
        print(f"SKIP {name}: no Drum Rack track")
        return False
    samples.mkdir(parents=True, exist_ok=True)
    copied = {}

    def copy(path):
        target = samples / path.name
        k = 1
        while copied.get(target.name, path) != path:
            target = samples / f"{path.stem}-{k}{path.suffix}"
            k += 1
        copied[target.name] = path
        shutil.copy2(path, target)
        return f"{samples.name}/{target.name}"

    rack = drum_track.find(".//DrumGroupDevice")
    if len(list(drum_track.iter("DrumGroupDevice"))) > 1:
        note("several Drum Racks on the track: the first kept")
    by_note = sorted(((128 - int(val(b, "BranchInfo/ReceivingNote")), b) for b in rack.find("Branches")), key=lambda x: x[0])
    placed = by_note
    if any(not FIRST_NOTE <= n < FIRST_NOTE + 16 for n, _ in by_note):
        note("rack notes outside 36..51: pads packed in note order")
        placed = [(FIRST_NOTE + i, b) for i, (_, b) in enumerate(by_note[:16])]
    kit_pads = [{} for _ in range(16)]
    levels = {}
    pad_of_note, name_of_pad, env_pads = {}, {}, set()
    for (original, _), (n, b) in zip(by_note, placed):
        pad, lv = drum_pad(set_path, b, copy)
        if pad is None:
            continue
        i = n - FIRST_NOTE
        kit_pads[i], levels[i] = pad, lv
        pad_of_note[original] = i
        name_of_pad[i] = pad["name"]
        if not pad["slot"]["one_shot"]:
            env_pads.add(i)
    loudest = max(s for s, _ in levels.values()) if levels else 0
    for i, (sv, pv) in levels.items():
        level = 100 * 10 ** ((sv + pv - loudest) / 20)
        slot = kit_pads[i]["slot"]
        if level > 100:
            slot["sample_gain_db"] = min(12, int(round(db(level / 100))))
            level = 100
        slot["output_level"] = int(round(level))
    if uses_sends(drum_track):
        note("Drum Rack track uses its sends (Reverb / Delay): not imported")

    clips = session_clips(drum_track, "MidiClip")
    if len(clips) > 16:
        note(f"{len(clips)} clips, first 16 kept")
    patterns = [pattern_from_clip(c, pad_of_note, name_of_pad, env_pads) for _, c in clips[:16]]
    engines = [{"name": name, "midi_channel": 1, "level_db": 0, "current_pattern": 0,
                "kit": {"name": name, "pads": kit_pads}, "patterns": patterns}]
    audio_tracks = [t for t in tracks if t.tag == "AudioTrack" and session_clips(t, "AudioClip")]
    if len(audio_tracks) > 3:
        note(f"{len(audio_tracks)} audio tracks, first 3 kept")
    for t in audio_tracks[:3]:
        e = audio_engine(set_path, root, t, len(engines), copy)
        if e:
            engines.append(e)
    for t in tracks:
        if t is not drum_track and t not in audio_tracks and t.tag != "ReturnTrack":
            note(f"track '{val(t, 'Name/EffectiveName')}' ({t.tag}) not imported")

    # Scene n = clip row n: the drum track's pattern n, the others their only pattern.
    scenes = [{"name": f"Scene {k + 1}", "patterns": [k, 0, 0, 0]} for k in range(min(8, len(patterns)))]
    preset = {
        "format": "oxo_drums_preset", "version": 1, "name": name, "sequencer_on": True, "swing": 50,
        "master_output_db": -6, "selected_engine": 0, "selected_pad": 0, "selected_scene": 0,
        "scenes": scenes, "engines": engines,
    }
    out_doc.write_text(json.dumps(preset, indent=1))
    hits = [sum(sum(1 for v in p.get("gate", {}).get("steps", []) if v) for p in pt["pads"]) for pt in patterns]
    print(f"{name}: {sum(1 for p in kit_pads if p)} pads, patterns {hits} hits, {len(engines) - 1} audio track(s), "
          f"{len(list(samples.iterdir()))} samples")
    for n in notes:
        print("  ! " + n)
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("inputs", type=Path, nargs="+")
    ap.add_argument("--name")
    ap.add_argument("--out", type=Path, default=LIBRARY / "User/Presets")
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    sets = []
    for p in a.inputs:
        if p.is_dir():
            sets += sorted(f for f in p.rglob("*.als") if "Backup" not in f.parts)
        else:
            sets.append(p)
    if a.name and len(sets) != 1:
        sys.exit("--name takes one set")
    ok = sum(convert(s.resolve(), a.name or s.resolve().parent.parent.name, a.out, a.force) for s in sets)
    print(f"{ok} / {len(sets)} converted into {a.out}")


if __name__ == "__main__":
    main()
