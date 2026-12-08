#include "launcher/LauncherConfig.hpp"
#include "TestTempDir.hpp"
#include "platform/DisplayRouting.hpp"
#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

int main() {
    namespace fs = std::filesystem;
    using namespace reg::launcher;
    const reg::test::TestTempDir fixture("reg-launcher-test-profile");
    const auto& root = fixture.path();
#ifdef _WIN32
    if (_putenv_s("LOCALAPPDATA", root.string().c_str()) != 0) {
        throw std::runtime_error("Cannot redirect test data directory");
    }
#else
    if (setenv("XDG_DATA_HOME", root.c_str(), 1) != 0) {
        throw std::runtime_error("Cannot redirect test data directory");
    }
#endif
    // Placement must avoid a Jetson-owned monitor during hot-plug.
    using reg::platform::selectUsableDisplay;
    assert(selectUsableDisplay(4, 4, {1, 2, 3, 4}) == 1);
    assert(selectUsableDisplay(3, 4, {1, 2, 3, 4}) == 3);
    assert(selectUsableDisplay(3, 0, {1, 4}) == 1);
    assert(selectUsableDisplay(4, 4, {4}) == 0);
    assert(selectUsableDisplay(1, 0, {}) == 0);
    assert(!profilePath("default").empty());
    assert(!validate(Profile{}).empty());
    Profile profile;
    profile.rtspUrl = "rtsp://user:password@localhost:8554/demo";
    profile.overlayDelayMs = 125;
    profile.metadataPort = 50011;
    profile.vtrSession=18446744073709551614ULL;
    profile.vtrCatalog="config/my shared catalogue.toml";
    profile.rawDisplay = 2;
    profile.overlayDisplay = 1;
    profile.telemetryDisplay = 3;
    profile.reservedJetsonDisplay = 4;
    profile.netImguiPort = 8899;
    profile.netImguiEnabled = false;
    profile.telemetryEnabled = false;
    profile.recordRetentionSec = 600;
    assert(validate(profile).empty());
    saveProfile("test_01", profile);
    const auto loaded = loadProfile("test_01");
    assert(loaded.rtspUrl == profile.rtspUrl);
    assert(loaded.overlayDelayMs == 125);
    assert(loaded.metadataPort == 50011);
    assert(loaded.vtrSession==profile.vtrSession&&loaded.vtrCatalog==profile.vtrCatalog);
    assert(loaded.rawDisplay == 2);
    assert(loaded.overlayDisplay == 1);
    assert(loaded.telemetryDisplay == 3);
    assert(loaded.reservedJetsonDisplay == 4);
    assert(loaded.netImguiPort == 8899);
    assert(!loaded.netImguiEnabled);
    assert(!loaded.telemetryEnabled);
    assert(loaded.recordRetentionSec == 600);
    const auto names = listProfiles();
    assert(std::find(names.begin(), names.end(), "test_01") != names.end());
    const auto recordingDir = root / "some path" / "blackbox";
    const auto args = arguments(loaded, recordingDir);
    const auto session=std::find(args.begin(),args.end(),"--vtr-session");
    assert(session!=args.end()&&*(session+1)=="18446744073709551614");
    const auto catalog=std::find(args.begin(),args.end(),"--vtr-catalog");
    assert(catalog!=args.end()&&std::filesystem::u8path(*(catalog+1))==(executableDirectory()/profile.vtrCatalog).lexically_normal());
    auto legacy=profile;legacy.vtrSession=0;
    assert(!validate(legacy).empty());
    bool zeroRejected=false;
    try{(void)arguments(legacy,recordingDir);}catch(const std::invalid_argument&){zeroRejected=true;}
    assert(zeroRejected);
    // Simulate an existing profile written by an older Launcher. The
    // current saveProfile must reject invalid new settings.
    {std::ifstream in(profilePath("test_01"));
     std::string json((std::istreambuf_iterator<char>(in)),{});
     const auto old=json.find("18446744073709551614");
     assert(old!=std::string::npos);json.replace(old,20,"0");
     std::ofstream out(profilePath("legacy"));out<<json;}
    assert(loadProfile("legacy").vtrSession==42);
    auto invalid=profile;invalid.vtrCatalog.clear();assert(!validate(invalid).empty());
    assert(std::find(args.begin(), args.end(), "--disable-telemetry") != args.end());
    const auto reserved = std::find(args.begin(), args.end(), "--reserved-display");
    assert(reserved != args.end() && reserved + 1 != args.end() && *(reserved + 1) == "4");
    assert(std::find(args.begin(), args.end(), "--disable-netimgui") != args.end());
    const auto raw = std::find(args.begin(), args.end(), "--raw-display");
    assert(raw != args.end() && raw + 1 != args.end() && *(raw + 1) == "2");
    const auto port = std::find(args.begin(), args.end(), "--netimgui-port");
    assert(port != args.end() && port + 1 != args.end() && *(port + 1) == "8899");
    assert(std::find(args.begin(), args.end(), recordingDir.string()) != args.end());
    assert(redactCredentials(profile.rtspUrl) == "rtsp://***@localhost:8554/demo");
    const auto session1 = newSessionDirectory();
    const auto session2 = newSessionDirectory();
    assert(session1 != session2);
    saveSessionManifest(session1, "test_01", loaded);
    assert(fs::exists(session1 / "session.json"));
    std::ifstream manifest(session1 / "session.json");
    std::string content((std::istreambuf_iterator<char>(manifest)),
                         std::istreambuf_iterator<char>());
    assert(content.find("password") == std::string::npos);
    assert(content.find("***@") != std::string::npos);
    manifest.close(); // Windows prevents deletion of an open file.
    bool invalidNameRejected = false;
    try { saveProfile("../escape", profile); }
    catch (const std::exception&) { invalidNameRejected = true; }
    assert(invalidNameRejected);
    profile.rawDisplay = 4;
    assert(!validate(profile).empty()); // Jetson-reserved monitor cannot host Raw.
    profile.rawDisplay = 2;
    profile.overlayDisplay = 4;
    assert(!validate(profile).empty()); // Enabled Overlay cannot use Jetson monitor.
    profile.overlayDisplay = 1;
    profile.telemetryDisplay = 4;
    profile.telemetryEnabled = true;
    assert(!validate(profile).empty());
    profile.telemetryEnabled = false;
    assert(validate(profile).empty()); // Disabled windows do not reserve a monitor.
    profile.telemetryDisplay = 3;
    profile.reservedJetsonDisplay = 17;
    assert(!validate(profile).empty());
    profile.reservedJetsonDisplay = 4;
    profile.rawDisplay = 17;
    assert(!validate(profile).empty());
    profile.rawDisplay = 2;
    profile.netImguiPort = 0;
    assert(!validate(profile).empty());
    profile.netImguiPort = 8899;
    profile.reconnectMaxMs = 10;
    assert(!validate(profile).empty());
    std::cout << "launcher config tests passed\n";
}
