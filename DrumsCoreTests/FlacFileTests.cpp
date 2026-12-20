// FLAC (DrumsCore/FlacFile.hpp): the factory sample format. Fixtures:
// fixtures/flac_*.wav + the `flac -8 --no-padding` encodings of them.

#include "TestFramework.hpp"

#include <filesystem>
#include <string>
#include <unistd.h>
#include <vector>

#include "../DrumsCore/DrumsDocument.hpp"

using namespace oxo::drums;
namespace fs = std::filesystem;

namespace {

const char *kFixtures[] = {"flac_stereo24", "flac_mono16"};

std::vector<std::uint8_t> Fixture(const std::string &name) {
    std::optional<std::vector<std::uint8_t>> bytes = ReadFileBytes("fixtures/" + name);
    OXO_EXPECT(bytes.has_value());
    return bytes ? *bytes : std::vector<std::uint8_t>();
}

struct TempDir {
    std::string root;
    TempDir() {
        static int counter = 0;
        root = "/tmp/oxo_drums_flac_" + std::to_string(::getpid()) + "_" + std::to_string(++counter);
        fs::remove_all(root);
        fs::create_directories(root);
    }
    ~TempDir() { fs::remove_all(root); }
};

bool SameBits(const std::vector<float> &a, const std::vector<float> &b) {
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

} // namespace

OXO_TEST(FlacReadsAsTheSourceWavByteForByte) {
    TempDir dir;
    for (const char *name : kFixtures) {
        const std::vector<std::uint8_t> wav = Fixture(std::string(name) + ".wav");
        const std::vector<std::uint8_t> flac = Fixture(std::string(name) + ".flac");
        // A plain 44-byte-header PCM WAV comes back IDENTICAL (same depth, same layout).
        const std::optional<std::vector<std::uint8_t>> blob = flac::ToWav(flac.data(), flac.size());
        OXO_EXPECT(blob.has_value() && *blob == wav);
        const std::string path = JoinPath(dir.root, std::string(name) + ".flac");
        OXO_EXPECT(WriteFileBytes(path, flac));
        const std::optional<SampleFileAudio> fromFlac = ReadSampleFile(path);
        const std::optional<SampleFileAudio> fromWav = ReadSampleFile("fixtures/" + std::string(name) + ".wav");
        OXO_EXPECT(fromFlac.has_value() && fromWav.has_value());
        if (!fromFlac || !fromWav) continue;
        OXO_EXPECT_EQ(fromFlac->decoded.sampleRate, fromWav->decoded.sampleRate);
        OXO_EXPECT_EQ(fromFlac->decoded.channels, fromWav->decoded.channels);
        OXO_EXPECT(SameBits(fromFlac->decoded.samples, fromWav->decoded.samples));
        OXO_EXPECT_EQ(Blake2b128Hex(fromFlac->wav), Blake2b128Hex(fromWav->wav));
    }
}

OXO_TEST(MissingSampleFallsBackOnAnotherFormat) {
    TempDir dir;
    const std::string factory = JoinPath(dir.root, "Factory");
    const std::string folder = JoinPath(factory, "Samples/909");
    fs::create_directories(folder);
    const std::vector<std::uint8_t> wav = Fixture("flac_mono16.wav");
    const std::vector<std::uint8_t> flac = Fixture("flac_mono16.flac");
    OXO_EXPECT(WriteFileBytes(JoinPath(folder, "bd.flac"), flac));
    OXO_EXPECT(WriteFileBytes(JoinPath(folder, "sd.wav"), wav));
    OXO_EXPECT(WriteFileBytes(JoinPath(folder, "cp.flac"), flac));
    OXO_EXPECT(WriteFileBytes(JoinPath(folder, "cp.wav"), wav));
    // Siblings: the file itself first, then FLAC > WAV; only those two formats.
    OXO_EXPECT_EQ(ExistingSampleFile(JoinPath(folder, "bd.flac")), JoinPath(folder, "bd.flac"));
    OXO_EXPECT_EQ(ExistingSampleFile(JoinPath(folder, "bd.wav")), JoinPath(folder, "bd.flac"));
    OXO_EXPECT_EQ(ExistingSampleFile(JoinPath(folder, "cp.wav")), JoinPath(folder, "cp.wav"));
    OXO_EXPECT_EQ(ExistingSampleFile(JoinPath(folder, "sd.FLAC")), JoinPath(folder, "sd.wav"));
    OXO_EXPECT(ExistingSampleFile(JoinPath(folder, "bd.aif")).empty());
    OXO_EXPECT(ExistingSampleFile(JoinPath(folder, "tom.wav")).empty());

    // A kit saved on the WAV / FLAC names, the factory shipped in the other format.
    KitDoc kit = MakeDefaultKit();
    kit.pads[0].slot.samplePath = "$FACTORY/Samples/909/bd.wav";
    kit.pads[1].slot.samplePath = "$FACTORY/Samples/909/sd.flac";
    kit.pads[2].slot.samplePath = "$FACTORY/Samples/909/tom.wav";
    for (int i = 0; i < 2; ++i) kit.pads[(std::size_t)i].slot.sampleHash = "stale";
    const SampleFileReport report = ResolveSamples(kit, SampleRoots{JoinPath(dir.root, "data"), "", factory});
    OXO_EXPECT_EQ(report.read, 2);
    OXO_EXPECT_EQ((int)report.missing.size(), 1);
    OXO_EXPECT_EQ(kit.pads[0].slot.samplePath, JoinPath(folder, "bd.flac"));
    OXO_EXPECT_EQ(kit.pads[1].slot.samplePath, JoinPath(folder, "sd.wav"));
    for (int i = 0; i < 2; ++i) {
        OXO_EXPECT(kit.pads[(std::size_t)i].slot.sampleData == wav);
        OXO_EXPECT_EQ(kit.pads[(std::size_t)i].slot.sampleHash, Blake2b128Hex(wav));
    }
    // A re-save writes the file found.
    DocumentEncodeOptions options;
    options.roots = SampleRoots{JoinPath(dir.root, "data"), "", factory};
    const nlohmann::json j = EncodeKit(kit, options);
    OXO_EXPECT_EQ(j["pads"][0]["slot"]["sample_path"].get<std::string>(), std::string("$FACTORY/Samples/909/bd.flac"));
    OXO_EXPECT_EQ(j["pads"][1]["slot"]["sample_path"].get<std::string>(), std::string("$FACTORY/Samples/909/sd.wav"));
}
