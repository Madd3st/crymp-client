// Stand-in for the launcher test. No engine, network or installed assets.
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <process.h>
#include <string>
#include <thread>

using namespace std::chrono;
namespace fs = std::filesystem;

int wmain(int argc, wchar_t** argv)
{
    auto arg = [&](std::wstring name) -> std::wstring {
        for (int i = 1; i + 1 < argc; ++i)
            if (argv[i] == name) return argv[i+1];
        return {};
    };
    if (argc == 1) { std::this_thread::sleep_for(60s); return 0; }
    const fs::path data(_wgetenv(L"LOCALAPPDATA"));
    const fs::path log(arg(L"-logfile"));
    const int port = std::stoi(arg(L"+sv_port"));
    const bool fast = arg(L"+wb_qa_time_scale") == L"8";
    const auto secret = std::getenv("WARSBOTS_QA_PASSWORD");
    if (fast && (!secret || std::string(secret).size() < 16 || arg(L"+sv_DedicatedMaxRate") != L"1000")) return 21;
    if (!fast && (secret || !arg(L"+sv_DedicatedMaxRate").empty())) return 22;
    if (!arg(L"+sv_password").empty() || !fs::equivalent(log.parent_path().parent_path(), data.parent_path())) return 23;
    if (fs::is_empty(data / "WarsBots/Navmesh")) return 24;
    std::string mode;
    std::ifstream("scenario.txt") >> mode;
    fs::create_directories(data / "WarsBots/Logs");
    std::ofstream trace(data / "WarsBots/Logs/server.bots.log"), main(log);
    if (!trace || !main) return 25;
    const auto start = steady_clock::now();
    std::ofstream(data / "started.txt") << _getpid() << ' ' << port << ' '
        << duration_cast<milliseconds>(start.time_since_epoch()).count() << std::endl;
    if (mode == "cancel") { std::this_thread::sleep_for(60s); return 26; }
    trace << "0.01 [WarsBots] created EntityId=123\n0.02 [WarsBots] gate=1 levelReady=1 bots=15/15\n";
    if (fast && data.wstring().find(L"run-03") == std::wstring::npos)
        main << "[WarsBots] QA TIME SCALE requested=8.000 actual=8.000" << std::endl;
    if (!fast) {
        std::this_thread::sleep_for(1100ms);
        if (mode == "crash" && data.wstring().find(L"run-02") != std::wstring::npos) return 17;
        trace << "121.00 [WarsBots] done" << std::endl;
        if (arg(L"+map") == L"multiplayer/ps/shore")
            main << "[WarsBots] PS RESULT winner=1 reason=1 hq1=100 hq2=0" << std::endl;
    } else {
        for (;;) {
            double wall = duration<double>(steady_clock::now()-start).count();
            double game = wall * 8;
            if (data.wstring().find(L"run-02") != std::wstring::npos && wall > 4)
                game = 32 + (wall - 4) * 5;
            if (data.wstring().find(L"run-04") != std::wstring::npos && wall > 1)
                main << "[WarsBots] QA TIME SCALE reset reason=human_or_gate" << std::endl;
            trace << std::fixed << game << " [WarsBots] tick" << std::endl;
            if (wall > 15) return 27;
            std::this_thread::sleep_for(25ms);
        }
    }
    std::this_thread::sleep_for(30s);
    return 28;
}
