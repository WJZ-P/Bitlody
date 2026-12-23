// Scanning with this program as the scanner, see Main.cpp.
#include "host/PluginScanner.h"

#include "Support.h"

#include <algorithm>
#include <cstdlib>

using namespace bitlody;
using namespace bitlody::host;
using namespace bitlody::testing;

namespace {

PluginHost::ScanOptions onlyFolders(int timeoutMs = 60000) {
    PluginHost::ScanOptions o;
    o.defaultFolders = false;
    o.formats = {"VST3"};
    o.timeoutMs = timeoutMs;
    return o;
}

bool scanAndWait(PluginHost& host, bool everything = false) {
    host.scan(everything);
    return pumpUntil([&] { return !host.scanStatus().running; });
}

[[maybe_unused]] void setEnvironment(const char* name, const char* value) {
   #if JUCE_WINDOWS
    _putenv_s(name, value);
   #else
    setenv(name, value, 1);
   #endif
}

bool hasFailed(const PluginHost& host, const std::string& name, const std::string& why) {
    for (const auto& f : host.scanStatus().failed)
        if (f.find(name) == 0 && f.find(why) != std::string::npos) return true;
    return false;
}

}  // namespace

TEST_CASE("search folders are the usual ones plus the user's") {
    TempFolder temp;
    PluginHost host(temp.path, {});
    const auto usual = host.searchFolders("VST3");
    CHECK_FALSE(usual.empty());
    CHECK(host.searchFolders("AudioUnit").empty());

    host.addSearchFolder(temp.path);
    host.addSearchFolder(temp.path);
    CHECK(host.searchFolders("VST3").size() == usual.size() + 1);
    CHECK(PluginHost(temp.path, {}).searchFolders("VST3").back() == temp.path);     // remembered
    host.removeSearchFolder(temp.path);
    CHECK(host.searchFolders("VST3").size() == usual.size());

    PluginHost inMemory({}, {});        // no folder: nothing is written, everything else works
    inMemory.addSearchFolder(temp.path);
    CHECK(inMemory.searchFolders("VST3").back() == temp.path);
}

TEST_CASE("a scan of nothing ends") {
    TempFolder temp;
    PluginHost host(temp.path, thisProgram());
    host.setScanOptions(onlyFolders());
    int changes = 0;
    const auto connection = host.catalogChanged.connect([&] { ++changes; });
    CHECK(scanAndWait(host));
    CHECK(host.plugins().empty());
    CHECK(host.scanStatus().failed.empty());
    CHECK(changes > 0);
}

TEST_CASE("the stamp of a bundle notices changes deep inside") {
    TempFolder temp;
    const auto bundle = temp.path.getChildFile("X.vst3");
    const auto binary = bundle.getChildFile("Contents").getChildFile("x86_64-win").getChildFile("X.vst3");
    binary.create();
    binary.replaceWithText("one");
    const auto before = fileStamp(bundle);
    CHECK(fileStamp(bundle) == before);
    const auto when = binary.getLastModificationTime();
    binary.replaceWithText("three");
    binary.setLastModificationTime(when);       // an installer that keeps dates
    CHECK(fileStamp(bundle) != before);
    const auto second = fileStamp(bundle);
    binary.setLastModificationTime(when + juce::RelativeTime::days(1));
    CHECK(fileStamp(bundle) != second);
}

TEST_CASE("a scanner that does not start is not blamed on the plug-ins") {
    TempFolder temp;
    const auto folder = temp.path.getChildFile("plugins");
    folder.getChildFile("Some.vst3").create();
    const auto program = temp.path.getChildFile("not-a-program");
    program.replaceWithText("nothing to run");
    PluginHost host(temp.path, program);
    host.setScanOptions(onlyFolders());
    host.addSearchFolder(folder);
    REQUIRE(scanAndWait(host));
    CHECK(hasFailed(host, "The plug-in scanner could not be started", "not-a-program"));
    CHECK(host.scanStatus().failed.size() == 1);
}

TEST_CASE("files that are no plug-ins are reported and then left alone") {
    TempFolder temp;
    const auto folder = temp.path.getChildFile("plugins");
    folder.getChildFile("Fake.vst3").create();
    folder.getChildFile("deeper").getChildFile("readme.txt").create();
    folder.createSymbolicLink(folder.getChildFile("deeper").getChildFile("back"), false);       // needs special rights on Windows
    PluginHost host(temp.path, thisProgram());
    host.setScanOptions(onlyFolders());
    host.addSearchFolder(folder);
    REQUIRE(scanAndWait(host));
    CHECK(host.scanStatus().total == 1);
    CHECK(hasFailed(host, "Fake.vst3", "no usable plug-in"));
    REQUIRE(scanAndWait(host));
    CHECK(host.scanStatus().total == 0);
    CHECK(hasFailed(host, "Fake.vst3", "no usable plug-in"));
}

#ifdef BITLODY_TEST_SYNTH

TEST_CASE("scanning finds, describes and remembers plug-ins") {
    TempFolder temp;
    const auto folder = temp.path.getChildFile("音色 plug-ins");
    REQUIRE(juce::File(BITLODY_TEST_SYNTH).copyDirectoryTo(folder.getChildFile("sub").getChildFile("BitlodyTestSynth.vst3")));
    REQUIRE(juce::File(BITLODY_TEST_GAIN).copyDirectoryTo(folder.getChildFile("BitlodyTestGain.vst3")));
    std::string synth;
    {
        PluginHost host(temp.path, thisProgram());
        host.setScanOptions(onlyFolders());
        host.addSearchFolder(folder);
        REQUIRE(scanAndWait(host));
        INFO((host.scanStatus().failed.empty() ? std::string() : host.scanStatus().failed.front()));
        CHECK(host.scanStatus().total == 2);
        CHECK(host.scanStatus().done == 2);
        const auto found = host.plugins();
        REQUIRE(found.size() == 2);
        CHECK(found[0].ref.name == "BitlodyTestGain");      // sorted
        CHECK(found[0].ref.vendor == "Bitlody Tests");
        CHECK(found[0].category == "Fx|Dynamics");
        CHECK_FALSE(found[0].isInstrument);
        CHECK_FALSE(found[0].isNoteEffect);
        CHECK(found[0].numInputs == 2);
        CHECK(found[1].ref.format == "VST3");
        CHECK(found[1].isInstrument);
        CHECK(found[1].numOutputs == 2);
        CHECK(found[1].ref.version == BITLODY_VERSION);
        synth = found[1].ref.identifier;
        CHECK(host.find(synth) != nullptr);
        CHECK(host.find("nonsense") == nullptr);
        host.setFavourite(synth, true);
    }
    PluginHost next(temp.path, thisProgram());
    next.setScanOptions(onlyFolders());
    REQUIRE(next.find(synth));                              // without scanning again
    CHECK(next.find(synth)->favourite);

    REQUIRE(scanAndWait(next));
    CHECK(next.scanStatus().total == 0);                    // nothing is new
    CHECK(next.plugins().size() == 2);
    REQUIRE(scanAndWait(next, true));
    CHECK(next.scanStatus().total == 2);
    CHECK(next.find(synth)->favourite);

    folder.getChildFile("BitlodyTestGain.vst3").deleteRecursively();
    REQUIRE(scanAndWait(next));
    CHECK(next.plugins().size() == 1);
    next.removeSearchFolder(folder);
    REQUIRE(scanAndWait(next));
    CHECK(next.plugins().empty());
}

TEST_CASE("plug-ins that crash or talk nonsense do not disturb the others") {
    TempFolder temp;
    const auto folder = temp.path.getChildFile("plugins");
    for (const char* name : {"TestCrash", "TestAbort", "TestGarbage", "TestThrow", "TestFine"})
        REQUIRE(juce::File(BITLODY_TEST_CRASH).copyDirectoryTo(folder.getChildFile(juce::String(name) + ".vst3")));
    PluginHost host(temp.path, thisProgram());
    auto options = onlyFolders();
    options.parallel = 3;
    host.setScanOptions(options);
    host.addSearchFolder(folder);
    std::string seen;
    const auto connection = host.catalogChanged.connect([&] { seen += host.scanStatus().current + " "; });
    REQUIRE(scanAndWait(host));
    for (const auto& f : host.scanStatus().failed) UNSCOPED_INFO(f);
    CHECK(hasFailed(host, "TestCrash.vst3", "crashed"));
    CHECK(hasFailed(host, "TestAbort.vst3", "crashed"));
    CHECK(hasFailed(host, "TestGarbage.vst3", "crashed"));
    CHECK(hasFailed(host, "TestThrow.vst3", "licence not found"));
    CHECK(host.scanStatus().failed.size() == 4);
    CHECK(host.scanStatus().done == 5);
    REQUIRE(host.plugins().size() == 1);
    CHECK(host.plugins()[0].ref.path.find("TestFine") != std::string::npos);
    CHECK(seen.find("Test") != std::string::npos);

    // They are skipped from now on, also by the next start of the program, until their file changes.
    PluginHost next(temp.path, thisProgram());
    next.setScanOptions(options);
    CHECK(next.scanStatus().failed.size() == 4);
    REQUIRE(scanAndWait(next));
    CHECK(next.scanStatus().total == 0);
    CHECK(next.scanStatus().failed.size() == 4);
    const auto inside = folder.getChildFile("TestCrash.vst3").findChildFiles(juce::File::findFiles, true);
    REQUIRE_FALSE(inside.isEmpty());
    const auto& program = *std::max_element(inside.begin(), inside.end(), [](const auto& a, const auto& b) { return a.getSize() < b.getSize(); });
    REQUIRE(program.setLastModificationTime(juce::Time::getCurrentTime() + juce::RelativeTime::hours(1)));
    REQUIRE(scanAndWait(next));
    CHECK(next.scanStatus().total == 1);
}

TEST_CASE("a plug-in that hangs is stopped after a while") {
    TempFolder temp;
    const auto folder = temp.path.getChildFile("plugins");
    REQUIRE(juce::File(BITLODY_TEST_CRASH).copyDirectoryTo(folder.getChildFile("TestHang.vst3")));
    PluginHost host(temp.path, thisProgram());
    host.setScanOptions(onlyFolders(1500));
    host.addSearchFolder(folder);
    const auto start = juce::Time::getMillisecondCounter();
    REQUIRE(scanAndWait(host));
    CHECK(juce::Time::getMillisecondCounter() - start >= 1500);
    CHECK(hasFailed(host, "TestHang.vst3", "2 s"));
}

TEST_CASE("a plug-in that throws while it is started cannot take the program with it") {
    TempFolder temp;
    const auto folder = temp.path.getChildFile("plugins");
    REQUIRE(juce::File(BITLODY_TEST_CRASH).copyDirectoryTo(folder.getChildFile("TestMoody.vst3")));
    PluginHost host(temp.path, thisProgram());
    host.setScanOptions(onlyFolders());
    host.addSearchFolder(folder);
    REQUIRE(scanAndWait(host));
    REQUIRE(host.plugins().size() == 1);

    const auto create = [&] {
        std::string outcome;
        host.create(host.plugins()[0].ref, 48000, 256, [&](auto r) { outcome = r ? "fine" : r.error().code + ": " + r.error().message; });
        REQUIRE(pumpUntil([&] { return !outcome.empty(); }));
        return outcome;
    };
    CHECK(create() == "fine");
    for (int i = 0; i < 5; ++i) {
        setEnvironment("BITLODY_TEST_CRASH", "Throw");
        const auto outcome = create();
        setEnvironment("BITLODY_TEST_CRASH", "");
        CHECK(outcome.find("plugin_failed") == 0);
        CHECK(outcome.find("licence not found") != std::string::npos);
        CHECK(create() == "fine");
    }
}

TEST_CASE("a scan can be stopped and started again at any time") {
    TempFolder temp;
    const auto folder = temp.path.getChildFile("plugins");
    for (const char* name : {"AHang", "BHang", "CHang", "DFine"}) REQUIRE(juce::File(BITLODY_TEST_CRASH).copyDirectoryTo(folder.getChildFile(juce::String(name) + ".vst3")));
    auto host = std::make_unique<PluginHost>(temp.path, thisProgram());
    auto options = onlyFolders(60000);
    options.parallel = 4;
    host->setScanOptions(options);
    host->addSearchFolder(folder);
    host->scan();
    REQUIRE(pumpUntil([&] { return host->scanStatus().done == 1; }));       // the three others hang
    CHECK(host->scanStatus().running);
    host->scan();
    CHECK(host->scanStatus().running);
    CHECK(host->plugins().size() == 1);                                     // results of the first run are kept
    pump(200);
    const auto start = juce::Time::getMillisecondCounter();
    host->cancelScan();
    CHECK_FALSE(host->scanStatus().running);
    CHECK(host->scanStatus().failed.empty());                               // stopped is not failed
    host->scan();
    pump(100);
    host.reset();                                                           // while it runs
    CHECK(juce::Time::getMillisecondCounter() - start < 30000);             // nobody waited for the plug-ins
}

TEST_CASE("without a scanner program plug-ins are loaded in this process") {
    TempFolder temp;
    PluginHost host({}, {});
    host.setScanOptions(onlyFolders());
    host.addSearchFolder(juce::File(BITLODY_TEST_GAIN).getParentDirectory());
    REQUIRE(scanAndWait(host));
    REQUIRE(host.plugins().size() == 1);
    CHECK(host.plugins()[0].ref.name == "BitlodyTestGain");
}

#endif

#if JUCE_MAC
TEST_CASE("Audio Units come from the system's register") {
    TempFolder temp;
    PluginHost host(temp.path, thisProgram());
    PluginHost::ScanOptions options;
    options.formats = {"AudioUnit"};
    host.setScanOptions(options);
    REQUIRE(scanAndWait(host));
    for (const auto& f : host.scanStatus().failed) UNSCOPED_INFO(f);
    const auto* dls = host.resolve({"AudioUnit", "", "DLSMusicDevice", "Apple", "", ""});
    REQUIRE(dls);
    CHECK(dls->isInstrument);
    const auto* delay = host.resolve({"AudioUnit", "", "AUDelay", "Apple", "", ""});
    REQUIRE(delay);
    CHECK_FALSE(delay->isInstrument);
    for (const auto& p : host.plugins()) CHECK(p.category != "Mixer");
    REQUIRE(scanAndWait(host));
    CHECK(host.scanStatus().total == 0);        // versions are unchanged
}
#endif
