// flac_tool — compare sample files by their AUDIO (DrumsCore/SampleFiles.hpp
// ReadSampleFile: WAV / AIFF / FLAC, the factory / pack sample format).
//
//   flac_tool hash <file>...    `<sample_hash>  <file>`: the document's hash of
//                               the file's audio (a FLAC hashes like its WAV)
//   flac_tool same <a> <b>      same samples, bit for bit?
//
// Exit status 0 = ok, 1 = failure, 2 = usage.

#include "../../DrumsCore/SampleFiles.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace oxo::drums;

namespace {

bool SameSamples(const oxo::sampler::DecodedWaveSample &a, const oxo::sampler::DecodedWaveSample &b) {
    return a.sampleRate == b.sampleRate && a.channels == b.channels && a.samples.size() == b.samples.size()
        && (a.samples.empty() || std::memcmp(a.samples.data(), b.samples.data(), a.samples.size() * sizeof(float)) == 0);
}

int Hash(int argc, char **argv) {
    if (argc < 3) return 2;
    int status = 0;
    for (int i = 2; i < argc; ++i) {
        const std::optional<SampleFileAudio> audio = ReadSampleFile(argv[i]);
        if (!audio) {
            std::fprintf(stderr, "flac_tool: %s: unreadable\n", argv[i]);
            status = 1;
            continue;
        }
        std::printf("%s  %s\n", Blake2b128Hex(audio->wav).c_str(), argv[i]);
    }
    return status;
}

int Same(int argc, char **argv) {
    if (argc != 4) return 2;
    const std::optional<SampleFileAudio> a = ReadSampleFile(argv[2]), b = ReadSampleFile(argv[3]);
    if (!a || !b) {
        std::fprintf(stderr, "flac_tool: unreadable %s\n", !a ? argv[2] : argv[3]);
        return 1;
    }
    const bool same = SameSamples(a->decoded, b->decoded);
    std::printf("%s\n", same ? "same samples" : "DIFFERENT samples");
    return same ? 0 : 1;
}

} // namespace

int main(int argc, char **argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    int status = 2;
    if (mode == "hash") status = Hash(argc, argv);
    else if (mode == "same") status = Same(argc, argv);
    if (status == 2) {
        std::fprintf(stderr,
                     "usage: flac_tool hash <file>...\n"
                     "       flac_tool same <a> <b>\n");
    }
    return status;
}
