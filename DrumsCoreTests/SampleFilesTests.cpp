// Sample FILES: the document references its audio (DrumsCore/SampleFiles.hpp
// + the resolve / materialize / consolidate operations of DrumsDocument.hpp).
// Every test works in its own temp folder under /tmp.

#include "TestFramework.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <unistd.h>
#include <string>
#include <vector>

#include "../DrumsCore/DrumsDocument.hpp"

using namespace oxo::drums;
namespace fs = std::filesystem;

namespace {

struct TempTree {
    std::string root;
    TempTree() {
        static int counter = 0;
        root = "/tmp/oxo_drums_sample_files_" + std::to_string(::getpid()) + "_" + std::to_string(++counter);
        fs::remove_all(root);
        fs::create_directories(root);
    }
    ~TempTree() { fs::remove_all(root); }
    std::string Dir(const std::string &name) const {
        const std::string path = JoinPath(root, name);
        fs::create_directories(path);
        return path;
    }
};

std::vector<std::uint8_t> WavOf(float value, int frames = 64, int rate = 44100) {
    return oxo::sampler::SampleWaveCodec::WavData(std::vector<float>((std::size_t)frames, value), rate, 1);
}

std::string WriteWav(const std::string &folder, const std::string &name, float value, int frames = 64) {
    const std::string path = JoinPath(folder, name);
    OXO_EXPECT(WriteFileBytes(path, WavOf(value, frames)));
    return path;
}

int CountFiles(const std::string &folder) {
    int n = 0;
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(folder, ec)) { (void)entry; ++n; }
    return n;
}

} // namespace

OXO_TEST(Blake2b128MatchesTheReferenceVectors) {
    OXO_EXPECT_EQ(Blake2b128Hex(nullptr, 0), std::string("cae66941d9efbd404e4d88758ea67670"));
    const std::string abc = "abc";
    OXO_EXPECT_EQ(Blake2b128Hex((const std::uint8_t *)abc.data(), abc.size()),
                  std::string("cf4ab791c62b8d2b2109c90275287816"));
    std::vector<std::uint8_t> long_(1280);
    for (std::size_t i = 0; i < long_.size(); ++i) long_[i] = (std::uint8_t)(i % 256);
    OXO_EXPECT_EQ(Blake2b128Hex(long_), std::string("825c7cfa8fc12c18f57b6046a548db9f"));
    // Block-aligned input (the last block is the final one).
    std::vector<std::uint8_t> aligned(128, 7);
    OXO_EXPECT_EQ(Blake2b128Hex(aligned).size(), (std::size_t)32);
    OXO_EXPECT(Blake2b128Hex(aligned) != Blake2b128Hex(std::vector<std::uint8_t>(127, 7)));
}

OXO_TEST(SampleRefsTokenizeAndExpandAgainstTheRoots) {
    const SampleRoots roots{"/Users/x/Music/Oxo Music/Oxo Drums", "/Users/x/Presets/Kits"};
    OXO_EXPECT_EQ(MakeSampleRef(roots.data + "/Recordings/a.wav", roots), std::string("$LIBRARY/Recordings/a.wav"));
    OXO_EXPECT_EQ(MakeSampleRef(roots.preset + "/Kit.samples/k.wav", roots), std::string("$PRESET/Kit.samples/k.wav"));
    OXO_EXPECT_EQ(MakeSampleRef("/Volumes/Samples/909/bd.wav", roots), std::string("/Volumes/Samples/909/bd.wav"));
    // The preset root wins when the document sits inside the data folder.
    const SampleRoots nested{"/data", "/data/User/Presets"};
    OXO_EXPECT_EQ(MakeSampleRef("/data/User/Presets/P.samples/x.wav", nested), std::string("$PRESET/P.samples/x.wav"));
    OXO_EXPECT_EQ(MakeSampleRef("/data/Recordings/x.wav", nested), std::string("$LIBRARY/Recordings/x.wav"));
    // A sibling folder that merely starts with the root's name is not under it.
    OXO_EXPECT_EQ(MakeSampleRef("/database/x.wav", nested), std::string("/database/x.wav"));

    OXO_EXPECT_EQ(ExpandSampleRef("$LIBRARY/Recordings/a.wav", roots), roots.data + "/Recordings/a.wav");
    OXO_EXPECT_EQ(ExpandSampleRef("$PRESET/k.wav", roots), roots.preset + "/k.wav");
    OXO_EXPECT_EQ(ExpandSampleRef("/abs/k.wav", roots), std::string("/abs/k.wav"));
    OXO_EXPECT_EQ(ExpandSampleRef("$PRESET/k.wav", SampleRoots{"/d", ""}), std::string()); // no preset root: unknown
    OXO_EXPECT_EQ(ExpandSampleRef("$LIBRARYX/k.wav", roots), std::string("$LIBRARYX/k.wav")); // not a token
    OXO_EXPECT_EQ(ExpandSampleRef("", roots), std::string());

    // $FACTORY: between the preset root and the data root.
    const SampleRoots all{"/data", "/data/User/Kits", "/Library/Oxo/Factory"};
    OXO_EXPECT_EQ(MakeSampleRef("/Library/Oxo/Factory/Samples/909/bd.wav", all), std::string("$FACTORY/Samples/909/bd.wav"));
    OXO_EXPECT_EQ(MakeSampleRef("/Library/Oxo/FactoryX/bd.wav", all), std::string("/Library/Oxo/FactoryX/bd.wav"));
    OXO_EXPECT_EQ(ExpandSampleRef("$FACTORY/Samples/909/bd.wav", all), std::string("/Library/Oxo/Factory/Samples/909/bd.wav"));
    OXO_EXPECT_EQ(ExpandSampleRef("$FACTORY/Samples/bd.wav", roots), std::string()); // no factory root: unknown
    const SampleRoots factoryInPreset{"/d", "/Library/Oxo/Factory", "/Library/Oxo/Factory"};
    OXO_EXPECT_EQ(MakeSampleRef("/Library/Oxo/Factory/Samples/bd.wav", factoryInPreset), std::string("$PRESET/Samples/bd.wav"));

    OXO_EXPECT_EQ(PathBasename("/a/b/kick.wav"), std::string("kick.wav"));
    OXO_EXPECT_EQ(PathStem("kick.v2.wav"), std::string("kick.v2"));
    OXO_EXPECT_EQ(PathExtension("kick.v2.wav"), std::string("wav"));
    OXO_EXPECT_EQ(PathExtension("kick"), std::string());
    OXO_EXPECT_EQ(SanitizeFileStem(" Kick / Snare: *? "), std::string("Kick - Snare- --"));
    OXO_EXPECT_EQ(SanitizeFileStem(""), std::string("sample"));

    OXO_EXPECT_EQ(std::string(kRecordingsFolder), std::string("User/Recordings"));
    OXO_EXPECT_EQ(std::string(kImportedFolder), std::string("User/Generated/Imported"));

    OXO_EXPECT(SamePathIgnoringCase("/a/Kick.wav", "/a/kick.WAV"));
    OXO_EXPECT(!SamePathIgnoringCase("/a/kick.wav", "/a/kick-1.wav"));
}

OXO_TEST(LibraryLocationFileOverridesTheDefault) {
    TempTree tree;
    const std::string support = tree.Dir("support");
    OXO_EXPECT_EQ(LibraryLocationOverride(support), std::string()); // no file
    OXO_EXPECT_EQ(LibraryLocationOverride(""), std::string());
    const std::string file = JoinPath(support, kLibraryLocationFile);
    auto write = [&file](const std::string &text) {
        OXO_EXPECT(WriteFileBytes(file, std::vector<std::uint8_t>(text.begin(), text.end())));
    };
    write("/Volumes/Big Disk/Oxo Drums/\n");
    OXO_EXPECT_EQ(LibraryLocationOverride(support), std::string("/Volumes/Big Disk/Oxo Drums"));
    write("D:\\Music\\Oxo Drums");
    OXO_EXPECT_EQ(LibraryLocationOverride(support), std::string("D:/Music/Oxo Drums"));
    write("D:\\");
    OXO_EXPECT_EQ(LibraryLocationOverride(support), std::string("D:/"));
    write("relative/path"); // refused: the default applies
    OXO_EXPECT_EQ(LibraryLocationOverride(support), std::string());
    write("");
    OXO_EXPECT_EQ(LibraryLocationOverride(support), std::string());
    OXO_EXPECT(!DefaultDataFolder().empty()); // HOME is set: the chosen location or ~/Music/...
}

OXO_TEST(ReadSampleFileTakesWavAsIsAndConvertsAiff) {
    TempTree tree;
    const std::string wav = WriteWav(tree.root, "a.wav", 0.5f);
    std::optional<SampleFileAudio> audio = ReadSampleFile(wav);
    OXO_EXPECT(audio.has_value());
    OXO_EXPECT(audio->wav == WavOf(0.5f));
    OXO_EXPECT_EQ(audio->decoded.FrameCount(), 64);
    // Not audio: refused (the Swift side converts such files into a blob).
    const std::string text = JoinPath(tree.root, "notes.txt");
    OXO_EXPECT(WriteFileBytes(text, std::vector<std::uint8_t>{'h', 'i'}));
    OXO_EXPECT(!ReadSampleFile(text).has_value());
    OXO_EXPECT(!ReadSampleFile(JoinPath(tree.root, "missing.wav")).has_value());
    OXO_EXPECT(!FileExists(tree.root)); // a folder is not a file
}

OXO_TEST(EncodeWritesRefsWithoutAudioAndResolveReadsThemBack) {
    TempTree tree;
    const std::string data = tree.Dir("data");
    const std::string presets = tree.Dir("presets");
    const std::string library = tree.Dir("library");
    const std::string kick = WriteWav(library, "kick.wav", 0.25f);
    const std::string rec = WriteWav(JoinPath(data, kRecordingsFolder), "20260927-120000 Snare.wav", 0.5f);
    const std::string cons = WriteWav(JoinPath(presets, "K.samples"), "hat.wav", 0.75f);
    const SampleRoots roots{data, presets};

    KitDoc kit = MakeDefaultKit();
    kit.name = "K";
    kit.pads[0].slot.samplePath = kick;
    kit.pads[0].slot.sampleData = WavOf(0.25f);
    kit.pads[0].slot.sampleLengthSmpl = 64;
    kit.pads[0].slot.sampleEndSmpl = 64;
    kit.pads[1].slot.samplePath = rec;
    kit.pads[1].slot.sampleData = WavOf(0.5f);
    oxo::sampler::SampleLayerDoc layer;
    layer.samplePath = cons;
    layer.sampleData = WavOf(0.75f);
    layer.sourceFileName = "hat.wav";
    kit.pads[1].slot.sampleLayers.push_back(layer);
    // An edit that was never written: the blob travels.
    kit.pads[2].slot.sampleData = WavOf(1.0f);
    kit.pads[2].slot.sourceFileName = "edited.wav";

    DocumentEncodeOptions options;
    options.roots = roots;
    const nlohmann::json j = EncodeKit(kit, options);
    const nlohmann::json &pads = j["pads"];
    OXO_EXPECT_EQ(pads[0]["slot"]["sample_path"].get<std::string>(), kick); // outside both roots: absolute
    OXO_EXPECT(!pads[0]["slot"].contains("sample_data"));
    OXO_EXPECT_EQ(pads[1]["slot"]["sample_path"].get<std::string>(),
                  std::string("$LIBRARY/") + kRecordingsFolder + "/20260927-120000 Snare.wav");
    OXO_EXPECT_EQ(pads[1]["slot"]["sample_layers"][0]["sample_path"].get<std::string>(),
                  std::string("$PRESET/K.samples/hat.wav"));
    OXO_EXPECT(!pads[1]["slot"]["sample_layers"][0].contains("sample_data"));
    OXO_EXPECT(pads[2]["slot"].contains("sample_data")); // unbacked: the blob is written
    OXO_EXPECT_EQ(pads[2]["slot"]["sample_path"].get<std::string>(), std::string());
    // The clipboard keeps both.
    options.omitBackedAudio = false;
    OXO_EXPECT(EncodeKit(kit, options)["pads"][0]["slot"].contains("sample_data"));

    KitDoc back;
    OXO_EXPECT(DecodeKit(j, back) == DecodeStatus::kSuccess);
    OXO_EXPECT(back.pads[0].slot.sampleData.empty());       // not read yet
    OXO_EXPECT_EQ((int)back.pads[1].slot.sampleLayers.size(), 1); // a referenced layer is not a hole
    const SampleFileReport report = ResolveSamples(back, roots);
    OXO_EXPECT_EQ(report.read, 3);
    OXO_EXPECT_EQ(report.materialized, 1); // the blob went to $LIBRARY/Imported
    OXO_EXPECT(report.missing.empty());
    OXO_EXPECT(back.pads[0].slot.sampleData == WavOf(0.25f));
    OXO_EXPECT_EQ(back.pads[0].slot.samplePath, kick);
    OXO_EXPECT_EQ(back.pads[0].slot.sampleHash, Blake2b128Hex(WavOf(0.25f)));
    OXO_EXPECT_EQ(back.pads[1].slot.samplePath, rec);
    OXO_EXPECT(back.pads[1].slot.sampleLayers[0].sampleData == WavOf(0.75f));
    OXO_EXPECT_EQ(back.pads[1].slot.sampleLayers[0].samplePath, cons);
    OXO_EXPECT(back.pads[2].slot.sampleData == WavOf(1.0f));
    OXO_EXPECT_EQ(back.pads[2].slot.samplePath.rfind(JoinPath(data, kImportedFolder), 0), (std::size_t)0);
    OXO_EXPECT(back.pads[2].slot.samplePath.find(" edited.wav") != std::string::npos);
    OXO_EXPECT(FileExists(back.pads[2].slot.samplePath));
    // A second resolve of the same document is a no-op: absolute paths pass through.
    const SampleFileReport again = ResolveSamples(back, roots);
    OXO_EXPECT_EQ(again.read, 0);
    OXO_EXPECT_EQ(again.materialized, 0);
}

// A factory document points into the shared Factory/Samples; another
// machine (another factory location) resolves the same refs. The factory
// root reached through a symlink (the dev machine's /Library link to the
// repo) tokenizes the REAL path too.
OXO_TEST(FactoryRefsTravelBetweenFactoryLocations) {
    TempTree tree;
    const std::string data = tree.Dir("data");
    const std::string repo = tree.Dir("repo/Factory");
    const std::string kick = WriteWav(JoinPath(repo, "Samples/909"), "bd.wav", 0.25f);
    fs::create_directories(JoinPath(tree.root, "lib"));
    const std::string link = JoinPath(tree.root, "lib/Factory");
    fs::create_directory_symlink(repo, link);
    const SampleRoots here{data, JoinPath(link, "Kits"), link};
    OXO_EXPECT_EQ(MakeSampleRef(kick, here), std::string("$FACTORY/Samples/909/bd.wav"));
    OXO_EXPECT_EQ(MakeSampleRef(JoinPath(link, "Samples/909/bd.wav"), here), std::string("$FACTORY/Samples/909/bd.wav"));

    KitDoc kit = MakeDefaultKit();
    kit.pads[0].slot.samplePath = kick;
    kit.pads[0].slot.sampleData = WavOf(0.25f);
    DocumentEncodeOptions options;
    options.roots = here;
    const nlohmann::json j = EncodeKit(kit, options);
    OXO_EXPECT_EQ(j["pads"][0]["slot"]["sample_path"].get<std::string>(), std::string("$FACTORY/Samples/909/bd.wav"));
    OXO_EXPECT(!j["pads"][0]["slot"].contains("sample_data"));

    const std::string other = tree.Dir("elsewhere/Factory");
    WriteWav(JoinPath(other, "Samples/909"), "bd.wav", 0.25f);
    KitDoc back;
    OXO_EXPECT(DecodeKit(j, back) == DecodeStatus::kSuccess);
    const SampleFileReport report = ResolveSamples(back, SampleRoots{data, "", other});
    OXO_EXPECT_EQ(report.read, 1);
    OXO_EXPECT(report.missing.empty());
    OXO_EXPECT_EQ(back.pads[0].slot.samplePath, JoinPath(other, "Samples/909/bd.wav"));
    OXO_EXPECT(back.pads[0].slot.sampleData == WavOf(0.25f));
    // No factory installed: missing, the ref kept for a re-save.
    KitDoc none;
    OXO_EXPECT(DecodeKit(j, none) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ((int)ResolveSamples(none, SampleRoots{data, "", ""}).missing.size(), 1);
}

// A consolidated preset copied WITHOUT its `.samples` folder (made on the
// iPad from factory samples): the same audio is found in the factory by
// file stem (another format allowed), hash-checked; a re-save points at it.
OXO_TEST(ResolveFindsGoneCopiesInTheFactory) {
    TempTree tree;
    const std::string data = tree.Dir("data");
    const std::string presets = tree.Dir("presets");
    const std::string factory = tree.Dir("Factory");
    const std::string kick = WriteWav(JoinPath(factory, "Samples/Pack/Drums"), "BD 1.wav", 0.25f);
    WriteWav(JoinPath(factory, "Samples/Other"), "SD 1.wav", 0.9f); // same name, other audio
    const SampleRoots roots{data, presets, factory};

    PadDoc pad = MakeDefaultPad(0);
    pad.slot.samplePath = "$PRESET/Set.samples/BD 1.flac";
    pad.slot.sampleHash = Blake2b128Hex(WavOf(0.25f));
    pad.slot.sourceFileName = "BD 1.wav";
    oxo::sampler::SampleLayerDoc other;
    other.samplePath = "$PRESET/Set.samples/SD 1.flac";
    other.sampleHash = Blake2b128Hex(WavOf(0.5f));
    pad.slot.sampleLayers.push_back(other);
    oxo::sampler::SampleLayerDoc noHash;
    noHash.samplePath = "$PRESET/Set.samples/BD 1.flac";
    pad.slot.sampleLayers.push_back(noHash);

    const SampleFileReport report = ResolveSamples(pad, roots);
    OXO_EXPECT_EQ(report.found, 1);
    OXO_EXPECT_EQ(pad.slot.samplePath, kick);
    OXO_EXPECT(pad.slot.sampleData == WavOf(0.25f));
    OXO_EXPECT_EQ((int)report.missing.size(), 2);
    OXO_EXPECT(pad.slot.sampleLayers[0].sampleData.empty());
    OXO_EXPECT(pad.slot.sampleLayers[1].sampleData.empty());
    DocumentEncodeOptions options;
    options.roots = roots;
    OXO_EXPECT_EQ(EncodePad(pad, options)["slot"]["sample_path"].get<std::string>(),
                  std::string("$FACTORY/Samples/Pack/Drums/BD 1.wav"));
}

// A host session / preset of an OLDER factory: `$FACTORY` refs into
// folders since flattened, WAVs since converted (other bytes, the hash no
// longer matches). Same stem + same length, the most folder names shared
// with the old path wins; a tie or another length stays missing.
OXO_TEST(ResolveFollowsAReorganizedFactory) {
    TempTree tree;
    const std::string data = tree.Dir("data");
    const std::string factory = tree.Dir("Factory");
    const std::string kick = WriteWav(JoinPath(factory, "Samples/Gold"), "BD 1.wav", 0.25f);
    WriteWav(JoinPath(factory, "Samples/Oxo"), "BD 1.wav", 0.5f);           // same name, other pack
    WriteWav(JoinPath(factory, "Samples/Gold"), "SD 1.wav", 0.5f, 32);      // other length
    WriteWav(JoinPath(factory, "Samples/A"), "HH 1.wav", 0.5f);
    WriteWav(JoinPath(factory, "Samples/B"), "HH 1.wav", 0.5f);             // tie
    const SampleRoots roots{data, "", factory};

    PadDoc pad = MakeDefaultPad(0);
    pad.slot.samplePath = "$FACTORY/Samples/Gold/Kit 1/BD 1.wav";
    pad.slot.sampleHash = Blake2b128Hex(WavOf(0.3f)); // the old WAV's bytes
    pad.slot.sampleLengthSmpl = 64;
    oxo::sampler::SampleLayerDoc hat;
    hat.samplePath = "$FACTORY/Samples/Kit 1/HH 1.wav";
    hat.sampleHash = Blake2b128Hex(WavOf(0.3f));
    pad.slot.sampleLayers.push_back(hat);
    oxo::sampler::SampleLayerDoc user;
    user.samplePath = "$LIBRARY/User/Samples/Gold/BD 1.wav"; // not a factory ref: hash required
    user.sampleHash = Blake2b128Hex(WavOf(0.3f));
    pad.slot.sampleLayers.push_back(user);

    const SampleFileReport report = ResolveSamples(pad, roots);
    OXO_EXPECT_EQ(report.found, 1);
    OXO_EXPECT_EQ(pad.slot.samplePath, kick);
    OXO_EXPECT_EQ(pad.slot.sampleHash, Blake2b128Hex(WavOf(0.25f)));
    OXO_EXPECT_EQ((int)report.missing.size(), 2);

    PadDoc snare = MakeDefaultPad(1);
    snare.slot.samplePath = "$FACTORY/Samples/Gold/Kit 1/SD 1.wav";
    snare.slot.sampleHash = Blake2b128Hex(WavOf(0.3f));
    snare.slot.sampleLengthSmpl = 64;
    OXO_EXPECT_EQ((int)ResolveSamples(snare, roots).missing.size(), 1);
}

OXO_TEST(ResolveFindsMovedFilesByNameAndKeepsMissingRefs) {
    TempTree tree;
    const std::string data = tree.Dir("data");
    const std::string presets = tree.Dir("presets");
    const SampleRoots roots{data, presets};
    // The document said "$PRESET/Old.samples/kick.wav"; the folder was
    // renamed by hand. Same name in another subfolder, same audio: found.
    WriteWav(JoinPath(presets, "New.samples"), "kick.wav", 0.25f);
    // Same name, different audio: the hash refuses it.
    WriteWav(JoinPath(presets, "other"), "snare.wav", 0.9f);

    PadDoc pad = MakeDefaultPad(0);
    pad.slot.samplePath = "$PRESET/Old.samples/kick.wav";
    pad.slot.sampleHash = Blake2b128Hex(WavOf(0.25f));
    oxo::sampler::SampleLayerDoc gone;
    gone.samplePath = "$PRESET/Old.samples/snare.wav";
    gone.sampleHash = Blake2b128Hex(WavOf(0.5f));
    gone.sourceFileName = "snare.wav";
    pad.slot.sampleLayers.push_back(gone);
    oxo::sampler::SampleLayerDoc unknownRoot;
    unknownRoot.samplePath = "$LIBRARY/Recordings/take.wav";
    pad.slot.sampleLayers.push_back(unknownRoot);

    const SampleFileReport report = ResolveSamples(pad, roots);
    OXO_EXPECT_EQ(report.found, 1);
    OXO_EXPECT_EQ(report.read, 1);
    OXO_EXPECT(pad.slot.sampleData == WavOf(0.25f));
    OXO_EXPECT_EQ(pad.slot.samplePath, JoinPath(presets, "New.samples/kick.wav"));
    OXO_EXPECT_EQ((int)report.missing.size(), 2);
    OXO_EXPECT_EQ(report.missing[0], std::string("snare.wav"));
    OXO_EXPECT_EQ(report.missing[1], std::string("take.wav"));
    // Missing layers keep a ref (expanded when the root is known) and no audio.
    OXO_EXPECT(pad.slot.sampleLayers[0].sampleData.empty());
    OXO_EXPECT_EQ(pad.slot.sampleLayers[0].samplePath, JoinPath(presets, "Old.samples/snare.wav"));
    OXO_EXPECT(SampleLayerMissing(pad.slot.sampleLayers[0].sampleData, pad.slot.sampleLayers[0].samplePath));
    OXO_EXPECT_EQ(pad.slot.sampleLayers[1].samplePath, JoinPath(data, "Recordings/take.wav"));
    // A re-encode writes the refs back, tokenized again.
    DocumentEncodeOptions options;
    options.roots = roots;
    const nlohmann::json j = EncodePad(pad, options);
    OXO_EXPECT_EQ(j["slot"]["sample_path"].get<std::string>(), std::string("$PRESET/New.samples/kick.wav"));
    OXO_EXPECT_EQ(j["slot"]["sample_layers"][0]["sample_path"].get<std::string>(), std::string("$PRESET/Old.samples/snare.wav"));
    OXO_EXPECT_EQ(j["slot"]["sample_layers"][1]["sample_path"].get<std::string>(), std::string("$LIBRARY/Recordings/take.wav"));
    // A `$PRESET` ref with no preset root (a clipboard) keeps its raw ref.
    PadDoc clip = MakeDefaultPad(0);
    clip.slot.samplePath = "$PRESET/x.wav";
    ResolveSamples(clip, SampleRoots{data, ""});
    OXO_EXPECT_EQ(clip.slot.samplePath, std::string("$PRESET/x.wav"));
}

OXO_TEST(ResolveClampsTheTrimToAChangedFile) {
    TempTree tree;
    const std::string data = tree.Dir("data");
    const std::string kick = WriteWav(tree.root, "kick.wav", 0.25f, 100);
    PadDoc pad = MakeDefaultPad(0);
    pad.slot.samplePath = kick;
    pad.slot.sampleLengthSmpl = 4000; // the file used to be longer
    pad.slot.sampleStartSmpl = 2000;
    pad.slot.sampleEndSmpl = 4000;
    ResolveSamples(pad, SampleRoots{data, ""});
    OXO_EXPECT_EQ(pad.slot.sampleLengthSmpl, 100);
    OXO_EXPECT_EQ(pad.slot.sampleEndSmpl, 100);
    OXO_EXPECT_EQ(pad.slot.sampleStartSmpl, 99);
}

OXO_TEST(MaterializeWritesUnbackedAudioToProcessed) {
    TempTree tree;
    const std::string data = tree.Dir("data");
    const SampleRoots roots{data, ""};
    PresetDoc preset = MakeDefaultPreset();
    PadDoc &pad = preset.engines[1].kit.pads[3];
    pad.name = "Kick: A/B";
    pad.slot.sampleData = WavOf(0.3f);
    pad.slot.samplePath.clear();
    oxo::sampler::SampleLayerDoc layer;
    layer.sampleData = WavOf(0.6f);
    pad.slot.sampleLayers.push_back(layer);
    preset.engines[0].kit.pads[0].slot.samplePath = "/nowhere/kick.wav"; // missing: not touched

    const SampleFileReport report = MaterializeUnbackedSamples(preset, roots);
    OXO_EXPECT_EQ(report.materialized, 2);
    OXO_EXPECT_EQ(report.failed, 0);
    const std::string processed = JoinPath(data, kProcessedFolder);
    OXO_EXPECT_EQ(CountFiles(processed), 2);
    OXO_EXPECT_EQ(pad.slot.samplePath.rfind(processed, 0), (std::size_t)0);
    OXO_EXPECT(pad.slot.samplePath.find(" Kick- A-B.wav") != std::string::npos);
    OXO_EXPECT(pad.slot.sampleLayers[0].samplePath.find(" Kick- A-B -2.wav") != std::string::npos); // same second, same stem
    OXO_EXPECT_EQ(pad.slot.sampleHash, Blake2b128Hex(WavOf(0.3f)));
    OXO_EXPECT(ReadSampleFile(pad.slot.samplePath)->wav == WavOf(0.3f));
    OXO_EXPECT_EQ(preset.engines[0].kit.pads[0].slot.samplePath, std::string("/nowhere/kick.wav"));
    // Nothing left to write.
    OXO_EXPECT_EQ(MaterializeUnbackedSamples(preset, roots).materialized, 0);
    // No data folder: the audio stays unbacked (the encoder embeds it).
    PadDoc orphan = MakeDefaultPad(0);
    orphan.slot.sampleData = WavOf(0.1f);
    OXO_EXPECT_EQ(MaterializeUnbackedSamples(orphan, SampleRoots{"", ""}).failed, 1);
    OXO_EXPECT(orphan.slot.samplePath.empty());
    OXO_EXPECT(EncodePad(orphan)["slot"].contains("sample_data"));
}

OXO_TEST(ConsolidateCopiesDedupesAndSuffixesClashes) {
    TempTree tree;
    const std::string data = tree.Dir("data");
    const std::string presets = tree.Dir("presets");
    const std::string libA = tree.Dir("libA");
    const std::string libB = tree.Dir("libB");
    const std::string kickA = WriteWav(libA, "kick.wav", 0.25f);
    const std::string kickB = WriteWav(libB, "kick.wav", 0.75f); // same name, other audio
    const std::string hat = WriteWav(libA, "hat.wav", 0.5f);

    KitDoc kit = MakeDefaultKit();
    kit.name = "My Kit";
    auto set = [](PadDoc &pad, const std::string &path, float value) {
        pad.slot.samplePath = path;
        pad.slot.sampleData = WavOf(value);
    };
    set(kit.pads[0], kickA, 0.25f);
    set(kit.pads[1], kickA, 0.25f); // the same file twice: one copy
    set(kit.pads[2], kickB, 0.75f); // name clash: suffixed
    set(kit.pads[3], hat, 0.5f);
    kit.pads[4].slot.sampleData = WavOf(0.9f); // unbacked: written straight into the folder under its source name
    kit.pads[4].slot.sourceFileName = "20260929-103640 take.wav";
    kit.pads[5].slot.samplePath = "/nowhere/gone.wav"; // missing: untouched
    // A take renamed under the waveform: the copy takes the user's name.
    set(kit.pads[10], WriteWav(data, "20260929-110000 Pad 11.wav", 0.3f), 0.3f);
    kit.pads[10].slot.displayFileName = "xyz";
    kit.pads[6].slot.sampleData = WavOf(0.6f); // unbacked, no source name: the sample's display name
    kit.pads[6].slot.displayFileName = "clap 3";
    kit.pads[7].slot.sampleData = WavOf(0.7f); // ...else the pad's
    kit.pads[7].name = "Rim";
    kit.pads[7].slot.sampleLayers.emplace_back();
    kit.pads[7].slot.sampleLayers[0].sampleData = WavOf(0.8f); // round-robin layer 2
    kit.pads[7].slot.sampleLayers[0].sourceFileName = "rim b.wav";

    const std::string folder = ConsolidatedSamplesFolder(presets, kit.name);
    OXO_EXPECT_EQ(folder, JoinPath(presets, "My Kit.samples"));
    WriteWav(folder, "stale.wav", 0.1f); // an orphan from before: swept
    SampleFileReport report = ConsolidateSamples(kit, folder);
    OXO_EXPECT_EQ(report.materialized, 8);
    OXO_EXPECT_EQ(report.failed, 0);
    OXO_EXPECT_EQ(CountFiles(folder), 8);
    OXO_EXPECT_EQ(kit.pads[0].slot.samplePath, JoinPath(folder, "kick.wav"));
    OXO_EXPECT_EQ(kit.pads[1].slot.samplePath, JoinPath(folder, "kick.wav")); // the same audio: one copy
    OXO_EXPECT_EQ(kit.pads[2].slot.samplePath, JoinPath(folder, "kick-1.wav"));
    OXO_EXPECT_EQ(kit.pads[3].slot.samplePath, JoinPath(folder, "hat.wav"));
    OXO_EXPECT_EQ(kit.pads[4].slot.samplePath, JoinPath(folder, "20260929-103640 take.wav"));
    OXO_EXPECT_EQ(kit.pads[5].slot.samplePath, std::string("/nowhere/gone.wav"));
    OXO_EXPECT_EQ(kit.pads[6].slot.samplePath, JoinPath(folder, "clap 3.wav"));
    OXO_EXPECT_EQ(kit.pads[7].slot.samplePath, JoinPath(folder, "Rim.wav"));
    OXO_EXPECT_EQ(kit.pads[7].slot.sampleLayers[0].samplePath, JoinPath(folder, "rim b.wav"));
    OXO_EXPECT_EQ(kit.pads[10].slot.samplePath, JoinPath(folder, "xyz.wav"));
    OXO_EXPECT(ReadSampleFile(kit.pads[2].slot.samplePath)->wav == WavOf(0.75f));
    OXO_EXPECT(FileExists(kickA)); // the sources stay
    OXO_EXPECT(!FileExists(JoinPath(folder, "stale.wav")));
    // Consolidating again: everything is already there, nothing is copied.
    report = ConsolidateSamples(kit, folder);
    OXO_EXPECT_EQ(report.materialized, 0);
    OXO_EXPECT_EQ(CountFiles(folder), 8);
    // The refs tokenize against the preset folder.
    DocumentEncodeOptions options;
    options.roots = SampleRoots{data, presets};
    const nlohmann::json j = EncodeKit(kit, options);
    OXO_EXPECT_EQ(j["pads"][2]["slot"]["sample_path"].get<std::string>(), std::string("$PRESET/My Kit.samples/kick-1.wav"));
    // A new pad pointing at kickA joins the existing copy (hash match).
    set(kit.pads[8], kickA, 0.25f);
    report = ConsolidateSamples(kit, folder);
    OXO_EXPECT_EQ(report.materialized, 0);
    OXO_EXPECT_EQ(kit.pads[8].slot.samplePath, JoinPath(folder, "kick.wav"));
    OXO_EXPECT_EQ(CountFiles(folder), 8);
    // The hat moves to pad 10 and pad 4 is cleared: the copy stays as is.
    kit.pads[9].slot = kit.pads[3].slot;
    kit.pads[3].slot = PadDoc().slot;
    report = ConsolidateSamples(kit, folder);
    OXO_EXPECT_EQ(report.materialized, 0);
    OXO_EXPECT_EQ(kit.pads[9].slot.samplePath, JoinPath(folder, "hat.wav"));
    OXO_EXPECT_EQ(CountFiles(folder), 8);
    // Another "hat.wav" replaces it: the old copy is stale, its name reused.
    set(kit.pads[9], WriteWav(libB, "hat.wav", 0.55f), 0.55f);
    kit.pads[9].slot.sampleHash.clear();
    report = ConsolidateSamples(kit, folder);
    OXO_EXPECT_EQ(report.materialized, 1);
    OXO_EXPECT_EQ(kit.pads[9].slot.samplePath, JoinPath(folder, "hat.wav"));
    OXO_EXPECT(ReadSampleFile(kit.pads[9].slot.samplePath)->wav == WavOf(0.55f));
    OXO_EXPECT_EQ(CountFiles(folder), 8);
    // A case-only clash is a clash (case-insensitive volumes): suffixed,
    // never written over the copies already there.
    set(kit.pads[11], WriteWav(tree.Dir("libC"), "KICK.wav", 0.35f), 0.35f);
    report = ConsolidateSamples(kit, folder);
    OXO_EXPECT_EQ(report.materialized, 1);
    OXO_EXPECT_EQ(CountFiles(folder), 9);
    OXO_EXPECT(ReadSampleFile(kit.pads[11].slot.samplePath)->wav == WavOf(0.35f));
    OXO_EXPECT(ReadSampleFile(kit.pads[0].slot.samplePath)->wav == WavOf(0.25f));
    OXO_EXPECT(ReadSampleFile(kit.pads[2].slot.samplePath)->wav == WavOf(0.75f));
}

OXO_TEST(ConsolidateDropsTheGeneratedFilesTechnicalNames) {
    OXO_EXPECT_EQ(MaterializedSampleStem("20261003-142501 Kick -2"), std::string("Kick"));
    OXO_EXPECT_EQ(MaterializedSampleStem("20261003-142501 Kick- A-B"), std::string("Kick- A-B"));
    OXO_EXPECT_EQ(MaterializedSampleStem("20261003-142501 -2"), std::string("-2"));
    OXO_EXPECT_EQ(MaterializedSampleStem("Kick -2"), std::string("Kick -2"));
    OXO_EXPECT_EQ(MaterializedSampleStem("2026100-142501 Kick"), std::string("2026100-142501 Kick"));

    TempTree tree;
    const std::string data = tree.Dir("data");
    const std::string presets = tree.Dir("presets");
    const SampleRoots roots{data, presets};
    KitDoc kit = MakeDefaultKit();
    kit.name = "Gen";
    auto set = [](PadDoc &pad, const std::string &path, float value) {
        pad.slot.samplePath = path;
        pad.slot.sampleData = WavOf(value);
    };
    set(kit.pads[0], WriteWav(tree.Dir("data/User/Generated/Processed"), "20261003-142501 Kick.wav", 0.2f), 0.2f);
    set(kit.pads[1], WriteWav(JoinPath(data, kProcessedFolder), "20261003-142501 Kick -2.wav", 0.3f), 0.3f);
    set(kit.pads[2], WriteWav(tree.Dir("data/User/Generated/Imported"), "20261003-142502 snare.wav", 0.4f), 0.4f);
    // Outside Generated (a take): the name is the user's, kept.
    set(kit.pads[3], WriteWav(tree.Dir("data/User/Recordings"), "20261003-142503 Pad 4.wav", 0.5f), 0.5f);
    // A processed edit shows its source's name under the waveform; a rename wins.
    set(kit.pads[4], WriteWav(JoinPath(data, kProcessedFolder), "20261003-142504 Pad 5.wav", 0.6f), 0.6f);
    kit.pads[4].slot.sourceFileName = "bd 2fullmoon.wav";
    set(kit.pads[5], WriteWav(JoinPath(data, kProcessedFolder), "20261003-142505 Pad 6.wav", 0.7f), 0.7f);
    kit.pads[5].slot.sourceFileName = "sd.wav";
    kit.pads[5].slot.displayFileName = "snare: tight";
    // Round-robin layer 2, renamed.
    kit.pads[5].slot.sampleLayers.emplace_back();
    kit.pads[5].slot.sampleLayers[0].sampleData = WavOf(0.8f);
    kit.pads[5].slot.sampleLayers[0].samplePath = WriteWav(tree.Dir("lib"), "sd b.wav", 0.8f);
    kit.pads[5].slot.sampleLayers[0].displayFileName = "snare b";
    const std::string folder = ConsolidatedSamplesFolder(presets, kit.name);
    const SampleFileReport report = ConsolidateSamples(kit, folder, roots);
    OXO_EXPECT_EQ(report.materialized, 7);
    OXO_EXPECT_EQ(kit.pads[4].slot.samplePath, JoinPath(folder, "bd 2fullmoon.wav"));
    OXO_EXPECT_EQ(kit.pads[5].slot.samplePath, JoinPath(folder, "snare- tight.wav"));
    OXO_EXPECT_EQ(kit.pads[5].slot.sampleLayers[0].samplePath, JoinPath(folder, "snare b.wav"));
    // Renamed again: the next consolidate follows, the old copy is swept.
    kit.pads[5].slot.displayFileName = "snare a";
    OXO_EXPECT_EQ(ConsolidateSamples(kit, folder, roots).materialized, 1);
    OXO_EXPECT_EQ(kit.pads[5].slot.samplePath, JoinPath(folder, "snare a.wav"));
    OXO_EXPECT(!FileExists(JoinPath(folder, "snare- tight.wav")));
    OXO_EXPECT_EQ(kit.pads[0].slot.samplePath, JoinPath(folder, "Kick.wav"));
    OXO_EXPECT_EQ(kit.pads[1].slot.samplePath, JoinPath(folder, "Kick-1.wav")); // other audio, same friendly name
    OXO_EXPECT_EQ(kit.pads[2].slot.samplePath, JoinPath(folder, "snare.wav"));
    OXO_EXPECT_EQ(kit.pads[3].slot.samplePath, JoinPath(folder, "20261003-142503 Pad 4.wav"));
    OXO_EXPECT(ReadSampleFile(kit.pads[1].slot.samplePath)->wav == WavOf(0.3f));
    // Again: in place, nothing copied.
    OXO_EXPECT_EQ(ConsolidateSamples(kit, folder, roots).materialized, 0);
}

OXO_TEST(ConsolidatePresetNamesCopiesByEngineAndPad) {
    TempTree tree;
    const std::string presets = tree.Dir("presets");
    const std::string lib = tree.Dir("lib");
    const std::string snare = WriteWav(lib, "sd606.wav", 0.4f);
    PresetDoc preset = MakeDefaultPreset();
    preset.name = "Beat";
    preset.engines[1].kit.pads[15].slot.samplePath = snare;
    preset.engines[1].kit.pads[15].slot.sampleData = WavOf(0.4f);
    const std::string folder = ConsolidatedSamplesFolder(presets, preset.name);
    const SampleFileReport report = ConsolidateSamples(preset, folder);
    OXO_EXPECT_EQ(report.materialized, 1);
    OXO_EXPECT_EQ(folder, JoinPath(presets, "Beat.samples"));
    OXO_EXPECT_EQ(preset.engines[1].kit.pads[15].slot.samplePath, JoinPath(folder, "sd606.wav"));
}

// THE FACTORIES (Shared/Resources/Factory = free, Oxo Factory = paid), each
// ALONE: every pad layer of every factory document (.oxd / .oxdtrack /
// .oxdkit / .oxdpad) resolves to a file inside that factory's Samples, and
// that file is found in its folder's audio listing — what the wave strip's
// "<" / ">" browse (mac `hostedLoadAdjacentSampleFile`, Windows
// `LoadAdjacentFile`: the folder of `samplePath`, audio files only).
static void CheckFactoryPadsBrowseTheirFolder(const std::string &relative) {
    const std::string factory = fs::weakly_canonical(relative).string();
    const std::string samples = JoinPath(factory, "Samples") + "/";
    if (!fs::is_directory(samples)) return; // run from DrumsCoreTests/
    TempTree tree;
    const SampleRoots base{tree.Dir("data"), "", factory};
    const std::vector<std::string> audio = {".wav", ".aif", ".aiff", ".aifc", ".caf", ".mp3",
                                            ".m4a", ".mp4", ".aac", ".flac"};
    auto isAudio = [&](const fs::path &p) {
        std::string ext = p.extension().string();
        for (char &c : ext) c = (char)std::tolower((unsigned char)c);
        return std::find(audio.begin(), audio.end(), ext) != audio.end();
    };
    std::vector<std::string> problems;
    int documents = 0, layers = 0;
    std::map<std::string, std::vector<std::string>> listings;
    for (const auto &entry : fs::recursive_directory_iterator(factory)) {
        const std::string ext = entry.path().extension().string();
        if (!entry.is_regular_file() || (ext != ".oxd" && ext != ".oxdtrack" && ext != ".oxdkit" && ext != ".oxdpad")) continue;
        const std::string rel = entry.path().string().substr(factory.size() + 1);
        const std::optional<std::vector<std::uint8_t>> bytes = ReadFileBytes(entry.path().string());
        const nlohmann::json object = nlohmann::json::parse(bytes->begin(), bytes->end(), nullptr, false);
        SampleRoots roots = base;
        roots.preset = entry.path().parent_path().string();
        auto check = [&](auto &doc) {
            ++documents;
            ResolveSamples(doc, roots);
            ForEachPad(doc, [&](PadDoc &pad) {
                for (SampleLayerRef layer : SampleLayerRefs(pad.slot)) {
                    if (layer.path->empty() && layer.data->empty()) continue;
                    ++layers;
                    const std::string &path = *layer.path;
                    const std::string what = rel + " [" + pad.name + "] ";
                    if (path.rfind(samples, 0) != 0) { problems.push_back(what + "outside Factory/Samples: " + path); continue; }
                    if (layer.data->empty()) { problems.push_back(what + "unreadable: " + path); continue; }
                    const fs::path file(path);
                    std::vector<std::string> &names = listings[file.parent_path().string()];
                    if (names.empty()) {
                        for (const auto &e : fs::directory_iterator(file.parent_path())) {
                            const std::string name = e.path().filename().string();
                            if (e.is_regular_file() && name[0] != '.' && isAudio(e.path())) names.push_back(name);
                        }
                    }
                    if (std::find(names.begin(), names.end(), file.filename().string()) == names.end()) {
                        problems.push_back(what + "not in its folder's audio listing: " + path);
                    }
                }
            });
        };
        switch (DocumentKindOf(object)) {
        case DocumentKind::kPreset: { PresetDoc d; if (DecodePreset(object, d) == DecodeStatus::kSuccess) check(d); else problems.push_back(rel + ": undecodable"); break; }
        case DocumentKind::kEngine: { EngineDoc d; if (DecodeEngineDocument(object, d) == DecodeStatus::kSuccess) check(d); else problems.push_back(rel + ": undecodable"); break; }
        case DocumentKind::kKit: { KitDoc d; if (DecodeKit(object, d) == DecodeStatus::kSuccess) check(d); else problems.push_back(rel + ": undecodable"); break; }
        case DocumentKind::kPad: { PadDoc d; if (DecodePad(object, d) == DecodeStatus::kSuccess) check(d); else problems.push_back(rel + ": undecodable"); break; }
        default: problems.push_back(rel + ": unknown document kind");
        }
    }
    int lonely = 0;
    for (const auto &[folder, names] : listings) lonely += names.size() < 2 ? 1 : 0;
    std::fprintf(stderr, "    %s: %d documents, %d pad layers, %zu sample folders (%d with a single file)\n",
                 relative.c_str(), documents, layers, listings.size(), lonely);
    for (const std::string &p : problems) std::fprintf(stderr, "    %s\n", p.c_str());
    OXO_EXPECT(documents > 0);
    OXO_EXPECT(problems.empty());
}

OXO_TEST(EveryFactoryPadBrowsesItsFactoryFolder) { CheckFactoryPadsBrowseTheirFolder("../Shared/Resources/Factory"); }
OXO_TEST(EveryOxoFactoryPadBrowsesItsFactoryFolder) {
    CheckFactoryPadsBrowseTheirFolder("../Shared/Resources/Oxo Factory");
}

// `$FACTORY` = the installed Oxo Factory once its Samples folder exists
// (an empty leftover folder does not hide the free Factory).
OXO_TEST(PickFactoryFolderPrefersAnInstalledOxoFactory) {
    TempTree tree;
    const std::string parent = tree.Dir("Oxo Drums");
    tree.Dir("Oxo Drums/Factory/Samples");
    OXO_EXPECT_EQ(PickFactoryFolder(parent), JoinPath(parent, "Factory"));
    tree.Dir("Oxo Drums/Oxo Factory");
    OXO_EXPECT_EQ(PickFactoryFolder(parent), JoinPath(parent, "Factory"));
    tree.Dir("Oxo Drums/Oxo Factory/Samples");
    OXO_EXPECT_EQ(PickFactoryFolder(parent), JoinPath(parent, "Oxo Factory"));
    OXO_EXPECT(PickFactoryFolder("").empty());
}

// A `$FACTORY` ref the Oxo Factory lacks is read from the free Factory
// (SampleRoots::factoryFallback, another format allowed) and stays a
// `$FACTORY` ref; any other ref never looks there.
OXO_TEST(ResolveFallsBackOnTheFreeFactory) {
    TempTree tree;
    const std::string data = tree.Dir("data");
    const std::string paid = tree.Dir("Oxo Factory");
    const std::string free = tree.Dir("Factory");
    const std::string shared = WriteWav(JoinPath(paid, "Samples/Oxo"), "BD 1.wav", 0.25f);
    WriteWav(JoinPath(free, "Samples/Oxo"), "BD 1.wav", 0.5f);
    WriteWav(JoinPath(free, "Samples/Mine"), "SD 1.wav", 0.75f);
    WriteWav(JoinPath(free, "Samples/Mine"), "HH 1.wav", 0.4f);
    SampleRoots roots{data, "", paid};
    roots.factoryFallback = free;

    PadDoc pad = MakeDefaultPad(0);
    pad.slot.samplePath = "$FACTORY/Samples/Oxo/BD 1.wav";
    oxo::sampler::SampleLayerDoc snare;
    snare.samplePath = "$FACTORY/Samples/Mine/SD 1.flac";
    pad.slot.sampleLayers.push_back(snare);
    oxo::sampler::SampleLayerDoc library;
    library.samplePath = "$LIBRARY/Samples/Mine/HH 1.wav";
    pad.slot.sampleLayers.push_back(library);

    const SampleFileReport report = ResolveSamples(pad, roots);
    OXO_EXPECT_EQ(pad.slot.samplePath, shared); // the active factory wins
    OXO_EXPECT(pad.slot.sampleData == WavOf(0.25f));
    OXO_EXPECT_EQ(pad.slot.sampleLayers[0].samplePath, JoinPath(free, "Samples/Mine/SD 1.wav"));
    OXO_EXPECT(pad.slot.sampleLayers[0].sampleData == WavOf(0.75f));
    OXO_EXPECT(pad.slot.sampleLayers[1].sampleData.empty());
    OXO_EXPECT_EQ((int)report.missing.size(), 1);
    DocumentEncodeOptions options;
    options.roots = roots;
    OXO_EXPECT_EQ(EncodePad(pad, options)["slot"]["sample_layers"][0]["sample_path"].get<std::string>(),
                  std::string("$FACTORY/Samples/Mine/SD 1.wav"));
}

OXO_TEST(MaterializeDedupesIdenticalAudioAndRoutesImports) {
    TempTree tree;
    const std::string data = tree.Dir("data");
    const std::string factory = tree.Dir("factory");
    const std::string outside = tree.Dir("icloud");
    const SampleRoots roots{data, outside, factory};

    // Sandbox check: only `$LIBRARY` and `$FACTORY` count (never `$PRESET` or external paths).
    OXO_EXPECT(IsSandboxSamplePath(JoinPath(data, "User/Samples/a.wav"), roots));
    OXO_EXPECT(IsSandboxSamplePath(JoinPath(factory, "Samples/Oxo/BD.wav"), roots));
    OXO_EXPECT(!IsSandboxSamplePath(JoinPath(outside, "kick.wav"), roots));

    // Identical deferred imports across two pads (and a second session) reuse one file in Imported.
    PresetDoc preset = MakeDefaultPreset();
    const auto kick = WavOf(0.42f);
    preset.engines[0].kit.pads[0].slot.sampleData = kick;
    preset.engines[0].kit.pads[0].slot.displayFileName = "lp mvoc2";
    preset.engines[0].kit.pads[0].slot.materializeToImported = true;
    preset.engines[1].kit.pads[0].slot.sampleData = kick;
    preset.engines[1].kit.pads[0].slot.displayFileName = "lp mvoc2";
    preset.engines[1].kit.pads[0].slot.materializeToImported = true;
    preset.engines[0].kit.pads[1].slot.sampleData = WavOf(0.84f);
    preset.engines[0].kit.pads[1].slot.displayFileName = "edited";
    preset.engines[0].kit.pads[1].slot.materializeToImported = false;

    const SampleFileReport report = MaterializeUnbackedSamples(preset, roots);
    OXO_EXPECT_EQ(report.materialized, 3);
    OXO_EXPECT_EQ(report.failed, 0);
    const std::string imported = JoinPath(data, kImportedFolder);
    const std::string processed = JoinPath(data, kProcessedFolder);
    OXO_EXPECT_EQ(CountFiles(imported), 1);
    OXO_EXPECT_EQ(CountFiles(processed), 1);
    OXO_EXPECT_EQ(preset.engines[0].kit.pads[0].slot.samplePath, preset.engines[1].kit.pads[0].slot.samplePath);
    OXO_EXPECT_EQ(preset.engines[0].kit.pads[0].slot.samplePath.rfind(imported, 0), (std::size_t)0);
    OXO_EXPECT_EQ(preset.engines[0].kit.pads[1].slot.samplePath.rfind(processed, 0), (std::size_t)0);
    OXO_EXPECT(!preset.engines[0].kit.pads[0].slot.materializeToImported);

    // Another session materializing the exact same audio reuses the existing Imported file.
    PadDoc secondSession = MakeDefaultPad(0);
    secondSession.slot.sampleData = kick;
    secondSession.slot.displayFileName = "lp mvoc2";
    secondSession.slot.materializeToImported = true;
    OXO_EXPECT_EQ(MaterializeUnbackedSamples(secondSession, roots).materialized, 1);
    OXO_EXPECT_EQ(CountFiles(imported), 1);
    OXO_EXPECT_EQ(secondSession.slot.samplePath, preset.engines[0].kit.pads[0].slot.samplePath);
}
