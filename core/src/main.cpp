#include "embedded_strategies.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

static const std::string LOCAL_VERSION = "2.0.0";
static const std::string SERVICE_NAME  = "zapret.service";
static const std::string UNIT_PATH     = "/etc/systemd/system/zapret.service";

namespace Color {
    constexpr const char* Reset    = "\033[0m";
    constexpr const char* Red      = "\033[31m";
    constexpr const char* Green    = "\033[32m";
    constexpr const char* Yellow   = "\033[33m";
    constexpr const char* Cyan     = "\033[36m";
    constexpr const char* DarkCyan = "\033[36m";
    constexpr const char* Gray     = "\033[37m";
    constexpr const char* DarkGray = "\033[90m";
}

void printColor(const std::string& msg, const char* col, bool nl = true) {
    std::cout << col << msg << Color::Reset;
    if (nl) std::cout << "\n";
}
void printGreen(const std::string& m)  { printColor(m, Color::Green); }
void printRed(const std::string& m)    { printColor(m, Color::Red); }
void printYellow(const std::string& m) { printColor(m, Color::Yellow); }

void clearScreen() {
    std::cout << "\033[2J\033[H" << std::flush;
}

void pausePrompt(const std::string& msg = "Press Enter to continue...") {
    std::cout << "\n" << msg << std::flush;
    std::string dummy;
    std::getline(std::cin, dummy);
}

std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

void replaceAll(std::string& s, const std::string& from, const std::string& to) {
    if (from.empty()) return;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
}

std::string shellEscape(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

struct CmdResult {
    int code = -1;
    std::string output;
};

CmdResult runCmd(const std::string& cmd) {
    CmdResult r;
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return r;
    std::array<char, 4096> buf{};
    while (fgets(buf.data(), static_cast<int>(buf.size()), pipe)) {
        r.output += buf.data();
    }
    int status = pclose(pipe);
    r.code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return r;
}

bool cmdExists(const std::string& name) {
    return runCmd("command -v " + shellEscape(name) + " >/dev/null 2>&1").code == 0;
}

std::string readFileText(const fs::path& p) {
    std::ifstream f(p);
    if (!f) return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool writeFileText(const fs::path& p, const std::string& content) {
    std::error_code ec;
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << content;
    return f.good();
}

std::string sha256File(const fs::path& p) {
    auto res = runCmd("sha256sum " + shellEscape(p.string()) + " 2>/dev/null | awk '{print $1}'");
    return trim(res.output);
}

std::string naturalKey(const std::string& name) {
    std::string out;
    size_t i = 0;
    while (i < name.size()) {
        if (std::isdigit(static_cast<unsigned char>(name[i]))) {
            std::string num;
            while (i < name.size() && std::isdigit(static_cast<unsigned char>(name[i]))) {
                num += name[i++];
            }
            if (num.size() < 8) out.append(8 - num.size(), '0');
            out += num;
        } else {
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(name[i++])));
        }
    }
    return out;
}

bool validatePortRanges(const std::string& input, std::string& cleaned) {
    cleaned.clear();
    for (char c : input) {
        if (!std::isspace(static_cast<unsigned char>(c))) cleaned += c;
    }
    if (cleaned.empty()) return false;
    std::stringstream ss(cleaned);
    std::string item;
    std::regex re(R"(^([1-9][0-9]{0,4})(-([1-9][0-9]{0,4}))?$)");
    while (std::getline(ss, item, ',')) {
        std::smatch m;
        if (!std::regex_match(item, m, re)) return false;
        int a = std::stoi(m[1].str());
        int b = m[3].matched ? std::stoi(m[3].str()) : a;
        if (a < 1 || a > 65535 || b < 1 || b > 65535 || a > b) return false;
    }
    return true;
}

std::string mergePortsForNft(const std::vector<std::string>& specs) {
    std::vector<std::pair<int, int>> intervals;
    for (const auto& spec : specs) {
        std::stringstream ss(spec);
        std::string tok;
        while (std::getline(ss, tok, ',')) {
            tok = trim(tok);
            if (tok.empty()) continue;
            auto dash = tok.find('-');
            try {
                int a = 0, b = 0;
                if (dash == std::string::npos) {
                    a = b = std::stoi(tok);
                } else {
                    a = std::stoi(tok.substr(0, dash));
                    b = std::stoi(tok.substr(dash + 1));
                }
                if (a >= 1 && b <= 65535 && a <= b) intervals.emplace_back(a, b);
            } catch (...) {}
        }
    }
    if (intervals.empty()) return "";
    std::sort(intervals.begin(), intervals.end());
    std::vector<std::pair<int, int>> merged;
    for (auto [l, r] : intervals) {
        if (merged.empty() || l > merged.back().second + 1) {
            merged.emplace_back(l, r);
        } else {
            merged.back().second = std::max(merged.back().second, r);
        }
    }
    std::ostringstream oss;
    for (size_t i = 0; i < merged.size(); ++i) {
        if (i) oss << ", ";
        if (merged[i].first == merged[i].second) oss << merged[i].first;
        else oss << merged[i].first << "-" << merged[i].second;
    }
    return oss.str();
}

std::vector<std::string> splitArgs(const std::string& line) {
    std::vector<std::string> args;
    std::string cur;
    bool inQuote = false;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (c == '"') {
            inQuote = !inQuote;
        } else if (std::isspace(static_cast<unsigned char>(c)) && !inQuote) {
            if (!cur.empty()) {
                args.push_back(cur);
                cur.clear();
            }
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) args.push_back(cur);
    return args;
}

struct GameFilterState {
    std::string mode = "disabled";
    std::string tcpRange = "1024-65535";
    std::string udpRange = "1024-65535";
    std::string status = "disabled";
    std::string valAll = "12";
    std::string valTcp = "12";
    std::string valUdp = "12";
};

struct YoutubeWSState {
    std::string mode = "ws-disorder";
    std::string options;
    std::string profile;
    bool enabled = true;
};

struct ParsedStrategy {
    std::string nftTcpPorts;
    std::string nftUdpPorts;
    bool youtubeWsActive = false;
    std::vector<std::string> nfqwsArgs;
};

struct StrategyEntry {
    std::string name;
    std::string content;
};

class ZapretManager {
public:
    fs::path root;
    fs::path coreDir;
    fs::path binDir;
    fs::path listsDir;
    fs::path luaDir;
    fs::path utilsDir;
    fs::path scriptsDir;
    fs::path customStratDir;

    explicit ZapretManager(const fs::path& r)
        : root(fs::weakly_canonical(r)),
          coreDir(root / "core"),
          binDir(coreDir / "bin"),
          listsDir(coreDir / "lists"),
          luaDir(coreDir / "lua"),
          utilsDir(coreDir / "utils"),
          scriptsDir(coreDir / "scripts"),
          customStratDir(coreDir / "strategies") {}

    void ensureUserLists() {
        std::error_code ec;
        fs::create_directories(listsDir, ec);
        fs::create_directories(utilsDir, ec);
        if (!fs::exists(listsDir / "ipset-exclude-user.txt"))
            writeFileText(listsDir / "ipset-exclude-user.txt", "203.0.113.113/32\n");
        if (!fs::exists(listsDir / "list-general-user.txt"))
            writeFileText(listsDir / "list-general-user.txt", "# Never leave this file empty\ndomain.example.abc\n");
        if (!fs::exists(listsDir / "list-exclude-user.txt"))
            writeFileText(listsDir / "list-exclude-user.txt", "domain.example.abc\n");
    }

    GameFilterState loadGameFilter() {
        GameFilterState st;
        fs::path f = utilsDir / "game_filter.enabled";
        if (!fs::exists(f)) return st;

        std::ifstream in(f);
        std::string line, tcpCand, udpCand;
        while (std::getline(in, line)) {
            line = trim(line);
            if (line.empty()) continue;
            auto eq = line.find('=');
            std::string k = toLower(eq == std::string::npos ? line : line.substr(0, eq));
            std::string v = eq == std::string::npos ? "" : trim(line.substr(eq + 1));
            if (k == "mode") st.mode = toLower(v);
            else if (k == "all") st.mode = "all";
            else if (k == "tcp") { if (v.empty()) st.mode = "tcp"; else tcpCand = v; }
            else if (k == "udp") { if (v.empty()) st.mode = "udp"; else udpCand = v; }
        }
        std::string cleaned;
        if (validatePortRanges(tcpCand, cleaned)) st.tcpRange = cleaned;
        if (validatePortRanges(udpCand, cleaned)) st.udpRange = cleaned;

        if (st.mode == "all") {
            st.status = "enabled (TCP and UDP)";
            st.valAll = st.tcpRange;
            st.valTcp = st.tcpRange;
            st.valUdp = st.udpRange;
        } else if (st.mode == "tcp") {
            st.status = "enabled (TCP)";
            st.valAll = st.tcpRange;
            st.valTcp = st.tcpRange;
            st.valUdp = "12";
        } else if (st.mode == "udp") {
            st.status = "enabled (UDP)";
            st.valAll = st.udpRange;
            st.valTcp = "12";
            st.valUdp = st.udpRange;
        } else {
            st.mode = "disabled";
            st.status = "disabled";
        }
        return st;
    }

    void saveGameFilter(const GameFilterState& st) {
        std::ostringstream oss;
        oss << "mode=" << st.mode << "\n"
            << "tcp=" << st.tcpRange << "\n"
            << "udp=" << st.udpRange << "\n";
        writeFileText(utilsDir / "game_filter.enabled", oss.str());
    }

    YoutubeWSState loadYoutubeWS() {
        YoutubeWSState st;
        fs::path f = utilsDir / "youtube_ws.enabled";
        std::string req = "ws-disorder";
        if (fs::exists(f)) {
            std::ifstream in(f);
            std::string line;
            while (std::getline(in, line)) {
                line = trim(line);
                if (line.size() >= 5 && toLower(line.substr(0, 5)) == "mode=") {
                    req = toLower(trim(line.substr(5)));
                }
            }
        } else {
            writeFileText(f, "mode=ws-disorder\n");
        }

        struct ModeDef { std::string name, actions, extra; };
        std::vector<ModeDef> modes = {
            {"disabled", "", ""},
            {"ws-fake",
             "--lua-desync=fake:blob=gz:tcp_seq=-10000:tcp_ack=-66000:ip_id=zero:repeats=5 "
             "--lua-desync=multidisorder:pos=1,midsld:ip_id=zero",
             "--blob=gz:0x00000000"},
            {"ws-disorder",
             "--lua-desync=multidisorder:pos=1,midsld-1:ip_id=zero",
             ""},
            {"ws-disorder2",
             "--lua-desync=multidisorder:pos=1,sld+2,midsld+2,endhost-3:ip_id=zero",
             ""}
        };

        ModeDef chosen = modes[0];
        for (const auto& m : modes) {
            if (m.name == req) { chosen = m; break; }
        }
        st.mode = chosen.name;
        st.enabled = (st.mode != "disabled");
        if (!st.enabled) return st;

        std::string luaComp = (luaDir / "wssize-compensate.lua").string();
        std::string luaRetr = (luaDir / "wssize-retry.lua").string();
        st.options = "--wf-tcp-empty=1 --ipcache-hostname=1 --lua-init=@\"" + luaComp +
                     "\" --lua-init=@\"" + luaRetr + "\"";
        if (!chosen.extra.empty()) st.options += " " + chosen.extra;

        st.profile = "--name=GooglevideoWS --filter-tcp=443 --hostlist-domains=googlevideo.com "
                     "--payload=all --in-range=-s1 --lua-desync=wssize_first_retry "
                     "--lua-desync=wssize_compensate --in-range=x --lua-desync=wssize:wsize=1:scale=1 "
                     "--payload=tls_client_hello " + chosen.actions + " --new";
        return st;
    }

    std::string getIpsetStatus() {
        fs::path f = listsDir / "ipset-all.txt";
        if (!fs::exists(f)) return "none";
        std::string txt = readFileText(f);
        if (trim(txt).empty()) return "any";
        if (txt.find("203.0.113.113/32") != std::string::npos) return "none";
        return "loaded";
    }

    std::string getCheckUpdatesStatus() {
        return fs::exists(utilsDir / "check_updates.enabled") ? "enabled" : "disabled";
    }

    std::string getInstalledStrategyName() {
        fs::path f = utilsDir / "installed_strategy.txt";
        if (!fs::exists(f) || !fs::exists(UNIT_PATH)) return "";
        return trim(readFileText(f));
    }

    // Все 24 стратегии вшиты в ядро + поддержка пользовательских .bat в core/strategies/
    std::vector<StrategyEntry> listStrategies() {
        std::map<std::string, std::string> byName;
        for (const auto& s : getEmbeddedStrategies()) {
            byName[s.name] = s.content;
        }
        if (fs::exists(customStratDir)) {
            for (const auto& entry : fs::directory_iterator(customStratDir)) {
                if (!entry.is_regular_file()) continue;
                if (entry.path().extension() == ".bat" &&
                    toLower(entry.path().filename().string()).rfind("service", 0) != 0) {
                    byName[entry.path().stem().string()] = readFileText(entry.path());
                }
            }
        }
        std::vector<StrategyEntry> res;
        res.reserve(byName.size());
        for (auto& [k, v] : byName) res.push_back({k, v});
        std::sort(res.begin(), res.end(), [](const StrategyEntry& a, const StrategyEntry& b) {
            return naturalKey(a.name) < naturalKey(b.name);
        });
        return res;
    }

    bool findStrategyByName(const std::string& nameOrPath, StrategyEntry& out) {
        std::string wanted = nameOrPath;
        if (fs::exists(nameOrPath) && fs::is_regular_file(nameOrPath)) {
            out.name = fs::path(nameOrPath).stem().string();
            out.content = readFileText(nameOrPath);
            return true;
        }
        if (wanted.size() > 4 && toLower(wanted.substr(wanted.size() - 4)) == ".bat") {
            wanted = wanted.substr(0, wanted.size() - 4);
        }
        for (const auto& s : listStrategies()) {
            if (s.name == wanted || toLower(s.name) == toLower(wanted)) {
                out = s;
                return true;
            }
        }
        return false;
    }

    bool parseStrategyContent(const std::string& content, ParsedStrategy& out) {
        std::istringstream in(content);
        auto gf = loadGameFilter();
        auto yt = loadYoutubeWS();

        std::string binStr   = binDir.string() + "/";
        std::string listsStr = listsDir.string() + "/";
        std::string luaStr   = luaDir.string() + "/";

        std::string combined;
        std::string line;
        int capture = 0;

        while (std::getline(in, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
                line.pop_back();
            std::string trimmed = trim(line);

            if (capture == 0) {
                if (toLower(trimmed).rfind("start ", 0) == 0) {
                    auto pos = toLower(trimmed).find("winws2.exe\"");
                    if (pos != std::string::npos) {
                        trimmed = trim(trimmed.substr(pos + 11));
                        capture = 1;
                    }
                }
            }

            if (capture == 1) {
                if (trimmed.empty()) continue;
                bool hasCaret = (!trimmed.empty() && trimmed.back() == '^');
                if (hasCaret) {
                    trimmed.pop_back();
                    trimmed = trim(trimmed);
                } else {
                    capture = 2;
                }
                replaceAll(trimmed, "%BIN%", binStr);
                replaceAll(trimmed, "%LISTS%", listsStr);
                replaceAll(trimmed, "%LUA%", luaStr);
                replaceAll(trimmed, "%GameFilter%", gf.valAll);
                replaceAll(trimmed, "%GameFilterTCP%", gf.valTcp);
                replaceAll(trimmed, "%GameFilterUDP%", gf.valUdp);
                replaceAll(trimmed, "%YoutubeWSOptions%", yt.options);
                replaceAll(trimmed, "%YoutubeWSProfile%", yt.profile);

                if (!trimmed.empty()) {
                    if (!combined.empty()) combined += " ";
                    combined += trimmed;
                }
            }
        }
        if (capture != 2) return false;

        auto tokens = splitArgs(combined);
        std::vector<std::string> tcpSpecs, udpSpecs;
        out.nfqwsArgs.clear();
        out.nfqwsArgs.push_back("--qnum=200");
        out.nfqwsArgs.push_back("--fwmark=0x40000000");
        out.nfqwsArgs.push_back("--chdir=" + binDir.string());
        out.youtubeWsActive = false;

        for (auto& tok : tokens) {
            if (tok.rfind("--wf-tcp-out=", 0) == 0) {
                tcpSpecs.push_back(tok.substr(13));
            } else if (tok.rfind("--wf-udp-out=", 0) == 0) {
                udpSpecs.push_back(tok.substr(13));
            } else if (tok.rfind("--wf-tcp-empty=", 0) == 0) {
                if (tok.substr(15) == "1") out.youtubeWsActive = true;
            } else if (tok.rfind("--wf-", 0) == 0) {
                // WinDivert-only flag
            } else {
                if (tok.find(":\\") != std::string::npos || tok.find("..\\") != std::string::npos ||
                    tok.find("/lists\\") != std::string::npos || tok.find("/lua\\") != std::string::npos ||
                    tok.find("/bin\\") != std::string::npos) {
                    std::replace(tok.begin(), tok.end(), '\\', '/');
                }
                out.nfqwsArgs.push_back(tok);
            }
        }

        out.nftTcpPorts = mergePortsForNft(tcpSpecs);
        out.nftUdpPorts = mergePortsForNft(udpSpecs);
        return true;
    }

    int emitEnvForShell(const std::string& strategyName) {
        StrategyEntry se;
        if (!findStrategyByName(strategyName, se)) {
            std::cerr << "Unknown strategy: " << strategyName << "\n";
            return 1;
        }
        ParsedStrategy ps;
        if (!parseStrategyContent(se.content, ps)) {
            std::cerr << "Failed to parse strategy: " << se.name << "\n";
            return 1;
        }
        std::cout << "ZAPRET_NFT_TCP=" << shellEscape(ps.nftTcpPorts) << "\n";
        std::cout << "ZAPRET_NFT_UDP=" << shellEscape(ps.nftUdpPorts) << "\n";
        std::cout << "ZAPRET_YT_WS=" << (ps.youtubeWsActive ? "1" : "0") << "\n";
        std::cout << "ZAPRET_ARGS=(";
        for (const auto& a : ps.nfqwsArgs) std::cout << shellEscape(a) << " ";
        std::cout << ")\n";
        return 0;
    }

    bool isServiceInstalled() { return fs::exists(UNIT_PATH); }
    bool isServiceActive()    { return runCmd("systemctl is-active --quiet " + SERVICE_NAME + " 2>/dev/null").code == 0; }
    bool isNfqwsRunning()     { return runCmd("pgrep -x nfqws2 >/dev/null 2>&1").code == 0; }

    // ===================== MENU ACTIONS =====================

    void actionServiceInstall() {
        clearScreen();
        auto list = listStrategies();
        std::cout << "Pick one of the options:\n";
        for (size_t i = 0; i < list.size(); ++i) {
            std::cout << "  " << (i + 1) << ". " << list[i].name << "\n";
        }
        std::cout << "  0. Back\n\n";
        std::cout << "Select option (0-" << list.size() << ", default: 0): " << std::flush;

        std::string line;
        std::getline(std::cin, line);
        line = trim(line);
        if (line.empty() || line == "0") return;

        size_t idx = 0;
        try { idx = std::stoul(line); } catch (...) { idx = 0; }
        if (idx < 1 || idx > list.size()) {
            std::cout << "Invalid option. Returning to the main menu.\n";
            pausePrompt();
            return;
        }

        const auto& selected = list[idx - 1];
        ParsedStrategy ps;
        if (!parseStrategyContent(selected.content, ps)) {
            printRed("Could not read the winws2 command from \"" + selected.name + "\".");
            pausePrompt();
            return;
        }

        std::cout << "\nFinal args:";
        for (const auto& a : ps.nfqwsArgs) std::cout << " " << a;
        std::cout << "\n\n";

        std::ostringstream dryCmd;
        dryCmd << "EXEDIR=" << shellEscape(binDir.string()) << " "
               << shellEscape((binDir / "nfqws2").string()) << " --dry-run";
        for (const auto& a : ps.nfqwsArgs) dryCmd << " " << shellEscape(a);
        dryCmd << " 2>&1";
        auto dry = runCmd(dryCmd.str());
        if (dry.code != 0) {
            printRed("[ERROR] nfqws2 --dry-run failed:");
            std::cout << dry.output << "\n";
            pausePrompt();
            return;
        }

        if (!cmdExists("systemctl")) {
            printYellow("[WARN] systemd не обнаружен в этой системе.");
            printYellow("Запускайте стратегию вручную через: ./\"" + selected.name + ".sh\"");
            pausePrompt();
            return;
        }

        runCmd("systemctl stop " + SERVICE_NAME + " >/dev/null 2>&1");
        runCmd("sysctl -w net.ipv4.tcp_timestamps=1 >/dev/null 2>&1");

        std::ostringstream unit;
        unit << "[Unit]\n"
             << "Description=Zapret DPI bypass software (" << selected.name << ")\n"
             << "After=network-online.target\n"
             << "Wants=network-online.target\n\n"
             << "[Service]\n"
             << "Type=simple\n"
             << "WorkingDirectory=" << binDir.string() << "\n"
             << "ExecStart=" << (scriptsDir / "run_strategy.sh").string()
             << " \"" << selected.name << "\" service\n"
             << "ExecStopPost=" << (scriptsDir / "fw_clear.sh").string() << "\n"
             << "Restart=on-failure\n"
             << "RestartSec=3\n\n"
             << "[Install]\n"
             << "WantedBy=multi-user.target\n";

        if (!writeFileText(UNIT_PATH, unit.str())) {
            printRed("Failed to write " + UNIT_PATH);
            pausePrompt();
            return;
        }

        writeFileText(utilsDir / "installed_strategy.txt", selected.name + "\n");
        runCmd("systemctl daemon-reload");
        auto en = runCmd("systemctl enable --now " + SERVICE_NAME + " 2>&1");
        if (en.code == 0) {
            printGreen("Service zapret installed and started (" + selected.name + ").");
        } else {
            printRed("Failed to start service:\n" + en.output);
        }
        pausePrompt();
    }

    void actionServiceRemove() {
        clearScreen();
        if (isServiceInstalled()) {
            if (cmdExists("systemctl")) {
                runCmd("systemctl disable --now " + SERVICE_NAME + " 2>&1");
            }
            std::error_code ec;
            fs::remove(UNIT_PATH, ec);
            fs::remove(utilsDir / "installed_strategy.txt", ec);
            if (cmdExists("systemctl")) runCmd("systemctl daemon-reload");
            printGreen("Service \"zapret\" removed.");
        } else {
            std::cout << "Service \"zapret\" is not installed.\n";
        }
        runCmd("pkill -9 -x nfqws2 2>/dev/null || true");
        runCmd(shellEscape((scriptsDir / "fw_clear.sh").string()));
        printGreen("Firewall rules cleared.");
        pausePrompt();
    }

    void actionServiceStatus() {
        clearScreen();
        std::string strat = getInstalledStrategyName();
        if (!strat.empty()) std::cout << "Service strategy installed from \"" << strat << "\"\n";
        if (isServiceActive()) std::cout << "\"zapret\" service is RUNNING.\n";
        else std::cout << "\"zapret\" service is NOT running.\n";

        bool nftActive = (runCmd("nft list table inet zapret >/dev/null 2>&1").code == 0);
        bool iptActive = (runCmd("iptables -t mangle -S ZAPRET_OUT >/dev/null 2>&1").code == 0);
        if (nftActive) std::cout << "\"nftables (inet zapret)\" rules are ACTIVE.\n";
        else if (iptActive) std::cout << "\"iptables (ZAPRET_OUT)\" rules are ACTIVE.\n";
        else std::cout << "Firewall redirect rules are NOT loaded.\n";

        if (!fs::exists(binDir / "nfqws2")) printRed("nfqws2 binary NOT found.");
        std::cout << "\n";

        if (isNfqwsRunning()) printGreen("Bypass (nfqws2) is RUNNING.");
        else printRed("Bypass (nfqws2) is NOT running.");

        pausePrompt();
    }

    void actionGameFilter() {
        while (true) {
            clearScreen();
            auto st = loadGameFilter();
            std::cout << "Select game filter option:\n";
            std::cout << "  1. " << (st.mode == "disabled" ? "* " : "  ") << "Disable\n";
            std::cout << "  2. " << (st.mode == "all"      ? "* " : "  ") << "TCP and UDP\n";
            std::cout << "  3. " << (st.mode == "tcp"      ? "* " : "  ") << "TCP\n";
            std::cout << "  4. " << (st.mode == "udp"      ? "* " : "  ") << "UDP\n\n";
            std::cout << "  5. Change TCP port range (current: " << st.tcpRange << ")\n";
            std::cout << "  6. Change UDP port range (current: " << st.udpRange << ")\n";
            std::cout << "  7. Change TCP and UDP port ranges\n\n";
            std::cout << "  0. Back\n\n";
            std::cout << "Select option (0-7, default: 0): " << std::flush;

            std::string ch;
            std::getline(std::cin, ch);
            ch = trim(ch);
            if (ch.empty() || ch == "0") return;

            if (ch == "1") st.mode = "disabled";
            else if (ch == "2") st.mode = "all";
            else if (ch == "3") st.mode = "tcp";
            else if (ch == "4") st.mode = "udp";
            else if (ch == "5" || ch == "6" || ch == "7") {
                std::string label = (ch == "5" ? "tcp" : (ch == "6" ? "udp" : "all"));
                std::cout << "\nChanging ports for " << label
                          << " (example: 1024-1934,1936-65535, default: 1024-65535)\n"
                          << "Enter ports/ranges: " << std::flush;
                std::string inp, cleaned;
                std::getline(std::cin, inp);
                if (!validatePortRanges(inp, cleaned)) {
                    printRed("Invalid input. Please enter valid ports/ranges.");
                    pausePrompt();
                    continue;
                }
                if (ch == "5" || ch == "7") st.tcpRange = cleaned;
                if (ch == "6" || ch == "7") st.udpRange = cleaned;
            } else {
                return;
            }
            saveGameFilter(st);
            std::cout << "\n";
            printYellow("Restart the zapret to apply the changes");
            pausePrompt();
        }
    }

    void actionIpsetSwitch() {
        clearScreen();
        fs::path listFile = listsDir / "ipset-all.txt";
        fs::path backupFile = listsDir / "ipset-all.txt.backup";
        std::string cur = getIpsetStatus();
        std::error_code ec;

        if (cur == "loaded") {
            std::cout << "Switching to none mode...\n";
            fs::copy_file(listFile, backupFile, fs::copy_options::overwrite_existing, ec);
            writeFileText(listFile, "203.0.113.113/32\n");
        } else if (cur == "none") {
            std::cout << "Switching to any mode...\n";
            writeFileText(listFile, "");
        } else {
            std::cout << "Switching to loaded mode...\n";
            if (fs::exists(backupFile)) {
                fs::copy_file(backupFile, listFile, fs::copy_options::overwrite_existing, ec);
            } else {
                printRed("Error: no backup to restore. Update list from service menu first");
            }
        }
        pausePrompt();
    }

    void actionCheckUpdatesSwitch() {
        clearScreen();
        fs::path flag = utilsDir / "check_updates.enabled";
        std::error_code ec;
        if (!fs::exists(flag)) {
            std::cout << "Enabling check updates...\n";
            writeFileText(flag, "ENABLED\n");
        } else {
            std::cout << "Disabling check updates...\n";
            fs::remove(flag, ec);
        }
        pausePrompt();
    }

    void actionYoutubeWSSwitch() {
        clearScreen();
        auto st = loadYoutubeWS();
        std::vector<std::string> modes = {"disabled", "ws-fake", "ws-disorder", "ws-disorder2"};
        std::cout << "\n  YouTube WS [" << st.mode << "]\n\n";
        for (size_t i = 0; i < modes.size(); ++i)
            std::cout << "  " << (i + 1) << ". " << modes[i] << "\n";
        std::cout << "  0. Back\n\nSelect option (0-" << modes.size() << ", default: 0): " << std::flush;

        std::string ch;
        std::getline(std::cin, ch);
        ch = trim(ch);
        size_t idx = 0;
        try { idx = std::stoul(ch); } catch (...) { return; }
        if (idx < 1 || idx > modes.size()) return;

        if (writeFileText(utilsDir / "youtube_ws.enabled", "mode=" + modes[idx - 1] + "\n")) {
            std::cout << "Restart the strategy or reinstall the service to apply the change\n";
        } else {
            printRed("Could not save the YouTube WS setting");
        }
        pausePrompt();
    }

    void actionReplaceActiveFakes() {
        clearScreen();
        struct FakeItem { std::string name; fs::path path; std::string hash; };
        std::vector<FakeItem> fakes;
        for (const auto& entry : fs::directory_iterator(binDir)) {
            if (!entry.is_regular_file() || entry.path().extension() != ".bin") continue;
            std::string stem = entry.path().stem().string();
            if (stem.rfind("ACTIVE_", 0) == 0) continue;
            fakes.push_back({stem, entry.path(), sha256File(entry.path())});
        }
        std::sort(fakes.begin(), fakes.end(), [](const FakeItem& a, const FakeItem& b) {
            return a.name < b.name;
        });
        if (fakes.empty()) {
            printRed("No .bin files were found in the bin folder.");
            pausePrompt();
            return;
        }

        auto matchName = [&](const fs::path& activePath) {
            if (!fs::exists(activePath)) return std::string("(not found)");
            std::string h = sha256File(activePath);
            for (const auto& f : fakes) if (!h.empty() && f.hash == h) return f.name;
            return std::string("(custom)");
        };

        while (true) {
            clearScreen();
            std::string curDisc = matchName(binDir / "ACTIVE_DISCORD_UDP.bin");
            std::string curGame = matchName(binDir / "ACTIVE_GAME_UDP.bin");

            std::cout << "\nEnter the fake type number and the fake file number to replace it with.\n"
                      << "Example: 1 4 (replaces Discord UDP with fake file under number 4)\n"
                      << "         2 1 (replaces GameFilter UDP with fake file under number 1)\n\n"
                      << "  ----------------------------------------\n\n"
                      << "Fake types:\n"
                      << "  1. Discord UDP     (current: " << curDisc << ")\n"
                      << "  2. GameFilter UDP  (current: " << curGame << ")\n\n"
                      << "Fake files:\n";
            for (size_t i = 0; i < fakes.size(); ++i)
                std::cout << "  " << (i + 1) << ". " << fakes[i].name << "\n";
            std::cout << "\n  0. Back (or press Enter)\n\nEnter choice: " << std::flush;

            std::string line;
            std::getline(std::cin, line);
            line = trim(line);
            if (line.empty() || line == "0") return;

            std::istringstream iss(line);
            int type = 0, num = 0;
            iss >> type >> num;
            if ((type != 1 && type != 2) || num < 1 || num > static_cast<int>(fakes.size())) {
                printRed("Invalid fake type or file number.");
                pausePrompt();
                continue;
            }
            fs::path dst = binDir / (type == 1 ? "ACTIVE_DISCORD_UDP.bin" : "ACTIVE_GAME_UDP.bin");
            std::error_code ec;
            fs::copy_file(fakes[num - 1].path, dst, fs::copy_options::overwrite_existing, ec);
            if (ec) printRed("Failed to replace the active fake file.");
            else printGreen("Active fake file replaced successfully.");
            pausePrompt();
        }
    }

    void actionIpsetUpdate() {
        clearScreen();
        std::string cur = getIpsetStatus();
        if (cur != "loaded") {
            printYellow("[WARNING] A successful update will reset the IPSet filter from '" + cur + "' to 'loaded'.");
        }
        std::cout << "Updating ipset-all...\n";
        std::string url = "https://raw.githubusercontent.com/Flowseal/zapret-discord-youtube/refs/heads/main/.service/ipset-service.txt";
        auto r = runCmd("curl -L -f -s -m 15 -o " + shellEscape((listsDir / "ipset-all.txt").string()) + " " + shellEscape(url));
        if (r.code == 0) printGreen("Finished");
        else printRed("Failed to download ipset-all.txt");
        pausePrompt();
    }

    void actionHostsUpdate() {
        clearScreen();
        std::cout << "Checking hosts file...\n";
        std::string url = "https://raw.githubusercontent.com/Flowseal/zapret-discord-youtube/refs/heads/main/.service/hosts";
        fs::path tmp = "/tmp/zapret_hosts.txt";
        auto r = runCmd("curl -L -f -s -m 15 -o " + shellEscape(tmp.string()) + " " + shellEscape(url));
        if (r.code != 0 || !fs::exists(tmp)) {
            printRed("Failed to download hosts file from repository");
            printYellow("Copy hosts file manually from " + url);
            pausePrompt();
            return;
        }
        std::ifstream in(tmp);
        std::string line, firstLine, lastLine;
        while (std::getline(in, line)) {
            line = trim(line);
            if (line.empty()) continue;
            if (firstLine.empty()) firstLine = line;
            lastLine = line;
        }
        std::string etcHosts = readFileText("/etc/hosts");
        bool needsUpdate = (etcHosts.find(firstLine) == std::string::npos || etcHosts.find(lastLine) == std::string::npos);
        if (needsUpdate) {
            printYellow("Hosts file needs to be updated.");
            std::cout << "Downloaded file: /tmp/zapret_hosts.txt\n"
                      << "Append to /etc/hosts automatically? (Y/N, default: N): " << std::flush;
            std::string ans;
            std::getline(std::cin, ans);
            if (toLower(trim(ans)) == "y") {
                std::ofstream out("/etc/hosts", std::ios::app);
                out << "\n# zapret-discord-youtube\n" << readFileText(tmp) << "\n";
                printGreen("/etc/hosts updated.");
            } else {
                printYellow("Please manually copy content from /tmp/zapret_hosts.txt to /etc/hosts");
            }
        } else {
            printGreen("Hosts file is up to date");
            std::error_code ec;
            fs::remove(tmp, ec);
        }
        pausePrompt();
    }

    void actionCheckUpdates(bool soft = false) {
        if (!soft) clearScreen();
        std::string url = "https://raw.githubusercontent.com/Flowseal/zapret-discord-youtube/main/.service/version.txt";
        auto r = runCmd("curl -L -f -s -m 5 -H 'Cache-Control: no-cache' " + shellEscape(url));
        std::string gh = trim(r.output);
        if (r.code != 0 || gh.empty()) {
            printYellow("Warning: failed to fetch the latest version. This warning does not affect the operation of zapret");
            if (!soft) pausePrompt();
            return;
        }
        if (gh == LOCAL_VERSION) {
            printGreen("Latest version installed: " + LOCAL_VERSION);
        } else {
            printYellow("New version available: " + gh);
            std::cout << "Release page: https://github.com/Flowseal/zapret-discord-youtube/releases/tag/" << gh << "\n";
        }
        if (!soft) pausePrompt();
    }

    void actionDiagnostics() {
        clearScreen();
        printGreen("Zapret is installed in: '" + root.string() + "'");
        std::cout << "\n";

        if (cmdExists("nft")) printGreen("nftables check passed");
        else if (cmdExists("iptables")) printYellow("[?] nft not found, fallback to iptables is active");
        else printRed("[X] Neither nft nor iptables found. Run ./install.sh to auto-install");
        std::cout << "\n";

        const char* hp = std::getenv("http_proxy");
        const char* hsp = std::getenv("https_proxy");
        const char* ap = std::getenv("all_proxy");
        if ((hp && *hp) || (hsp && *hsp) || (ap && *ap)) {
            printYellow("[?] Proxy environment variables detected (http_proxy/https_proxy/all_proxy)");
            printYellow("Make sure it's valid or disable it if you don't use a proxy");
        } else {
            printGreen("Proxy check passed");
        }
        std::cout << "\n";

        std::string ts = trim(readFileText("/proc/sys/net/ipv4/tcp_timestamps"));
        if (ts == "1") {
            printGreen("TCP timestamps check passed");
        } else {
            printYellow("[?] TCP timestamps are disabled. Enabling timestamps...");
            if (runCmd("sysctl -w net.ipv4.tcp_timestamps=1 >/dev/null 2>&1").code == 0)
                printGreen("TCP timestamps successfully enabled");
            else
                printRed("[X] Failed to enable TCP timestamps");
        }
        std::cout << "\n";

        if (fs::exists(binDir / "nfqws2")) printGreen("nfqws2 binary check passed");
        else printRed("[X] core/bin/nfqws2 NOT found. Run ./install.sh");
        std::cout << "\n";

        bool nonAscii = std::any_of(root.string().begin(), root.string().end(),
                                    [](unsigned char c) { return c >= 128; });
        if (nonAscii) {
            printYellow("[?] The path where Zapret is installed contains Cyrillic/non-ASCII characters");
            printYellow("If bypass doesn't work, move Zapret to e.g. /opt/zapret-linux");
        } else {
            printGreen("Cyrillic path check passed");
        }
        std::cout << "\n";

        auto vpn = runCmd("ip link show 2>/dev/null | grep -iE 'tun[0-9]|wg[0-9]|singbox|happ|xray|nekoray' || true");
        if (!trim(vpn.output).empty()) {
            printYellow("[?] Active VPN/TUN interfaces found. Some VPNs can conflict with zapret");
            printYellow("Make sure that conflicting VPNs are disabled");
        } else {
            printGreen("VPN check passed");
        }
        std::cout << "\n";

        std::string hosts = readFileText("/etc/hosts");
        if (hosts.find("youtube.com") != std::string::npos || hosts.find("youtu.be") != std::string::npos) {
            printYellow("[?] Your /etc/hosts contains entries for youtube.com or youtu.be. This may cause problems with YouTube access");
            std::cout << "\n";
        }

        auto conf = runCmd("pgrep -a -f 'nfqws|goodbyedpi|byedpi|ciadpi|tpws' 2>/dev/null | grep -v nfqws2 || true");
        if (!trim(conf.output).empty()) {
            printRed("[X] Conflicting bypass processes found:\n" + trim(conf.output));
        } else {
            printGreen("Conflicting bypass check passed");
        }
        std::cout << "\n";

        std::cout << "Do you want to clear the Discord cache (Stable, PTB, Canary, Vesktop)? (Y/N) (default: Y) " << std::flush;
        std::string ans;
        std::getline(std::cin, ans);
        ans = toLower(trim(ans));
        if (ans.empty() || ans == "y") {
            const char* sudoUser = std::getenv("SUDO_USER");
            fs::path homeDir = (sudoUser && *sudoUser)
                ? (fs::path("/home") / sudoUser)
                : fs::path(std::getenv("HOME") ? std::getenv("HOME") : "/root");
            std::vector<fs::path> dirs = {
                homeDir / ".config/discord",
                homeDir / ".config/discordptb",
                homeDir / ".config/discordcanary",
                homeDir / ".config/vesktop"
            };
            bool found = false;
            for (const auto& d : dirs) {
                if (!fs::exists(d)) continue;
                found = true;
                runCmd("pkill -f " + shellEscape(d.filename().string()) + " 2>/dev/null || true");
                for (const auto& sub : {"Cache", "Code Cache", "GPUCache"}) {
                    fs::path p = d / sub;
                    std::error_code ec;
                    if (fs::exists(p)) {
                        fs::remove_all(p, ec);
                        if (!ec) printGreen("Successfully deleted " + p.string());
                        else printRed("Failed to delete " + p.string());
                    }
                }
            }
            if (!found) printRed("Discord installations were not found");
        }
        pausePrompt();
    }

    struct Target {
        std::string name;
        std::string url;
        std::string pingHost;
    };

    std::vector<Target> loadTargets() {
        std::vector<Target> list;
        fs::path f = utilsDir / "targets.txt";
        std::ifstream in(f);
        std::string line;
        std::regex re(R"(^\s*([A-Za-z0-9_]+)\s*=\s*\"([^\"]+)\"\s*$)");
        while (std::getline(in, line)) {
            std::smatch m;
            if (!std::regex_match(line, m, re)) continue;
            Target t;
            t.name = m[1].str();
            std::string val = m[2].str();
            if (val.rfind("PING:", 0) == 0) {
                t.pingHost = trim(val.substr(5));
            } else {
                t.url = val;
                std::string host = std::regex_replace(val, std::regex(R"(^https?://)"), "");
                auto slash = host.find('/');
                if (slash != std::string::npos) host = host.substr(0, slash);
                t.pingHost = host;
            }
            list.push_back(t);
        }
        return list;
    }

    void actionRunTests() {
        clearScreen();
        if (!cmdExists("curl")) {
            printYellow("[WARN] curl not found, trying auto-install...");
            runCmd("bash " + shellEscape((scriptsDir / "deps.sh").string()));
            if (!cmdExists("curl")) {
                printRed("[ERROR] curl is required for tests.");
                pausePrompt();
                return;
            }
        }
        if (isServiceInstalled()) {
            printRed("[ERROR] systemd service 'zapret' is installed");
            printYellow("         Remove the service before running tests");
            printYellow("         Choose '2. Remove Services' in the main menu");
            pausePrompt();
            return;
        }

        auto allStrats = listStrategies();
        printColor("\nSelect test type:", Color::Cyan);
        std::cout << "  [1] Standard tests (HTTP/TLS/ping)\n";
        std::cout << "  [2] DPI checkers (TCP 16-20 freeze)\n";
        std::cout << "Enter 1 or 2: " << std::flush;
        std::string tchoice;
        std::getline(std::cin, tchoice);
        bool dpiMode = (trim(tchoice) == "2");

        printColor("\nSelect test run mode:", Color::Cyan);
        std::cout << "  [1] All configs\n";
        std::cout << "  [2] Selected configs\n";
        std::cout << "Enter 1 or 2: " << std::flush;
        std::string mchoice;
        std::getline(std::cin, mchoice);

        std::vector<StrategyEntry> selected = allStrats;
        if (trim(mchoice) == "2") {
            selected.clear();
            printColor("\nAvailable configs:", Color::Cyan);
            for (size_t i = 0; i < allStrats.size(); ++i)
                std::cout << "  [" << (i + 1) << "] " << allStrats[i].name << "\n";
            std::cout << "Enter numbers (e.g. 1,3,5) or ranges (e.g. 2-7). '0' for all: " << std::flush;
            std::string sel;
            std::getline(std::cin, sel);
            if (trim(sel) == "0") {
                selected = allStrats;
            } else {
                std::set<size_t> picks;
                std::stringstream ss(sel);
                std::string part;
                while (std::getline(ss, part, ',')) {
                    part = trim(part);
                    auto d = part.find('-');
                    try {
                        if (d == std::string::npos) {
                            size_t n = std::stoul(part);
                            if (n >= 1 && n <= allStrats.size()) picks.insert(n - 1);
                        } else {
                            size_t a = std::stoul(part.substr(0, d));
                            size_t b = std::stoul(part.substr(d + 1));
                            for (size_t k = a; k <= b && k <= allStrats.size(); ++k)
                                if (k >= 1) picks.insert(k - 1);
                        }
                    } catch (...) {}
                }
                for (size_t idx : picks) selected.push_back(allStrats[idx]);
            }
            if (selected.empty()) {
                printYellow("No valid configs selected.");
                pausePrompt();
                return;
            }
        }

        std::string origIpset = getIpsetStatus();
        fs::path listFile = listsDir / "ipset-all.txt";
        fs::path tmpBak   = listsDir / "ipset-all.test-backup.txt";
        std::error_code ec;
        if (origIpset != "any") {
            printYellow("[WARNING] Ipset is in '" + origIpset + "' mode. Switching to 'any' for accurate tests...");
            if (fs::exists(listFile)) fs::copy_file(listFile, tmpBak, fs::copy_options::overwrite_existing, ec);
            writeFileText(listFile, "");
        }

        auto targets = loadTargets();
        size_t maxNameLen = 10;
        for (const auto& t : targets) maxNameLen = std::max(maxNameLen, t.name.size());

        printColor("\n============================================================", Color::Cyan);
        printColor("                 ZAPRET CONFIG TESTS", Color::Cyan);
        printColor(std::string("                 Mode: ") + (dpiMode ? "DPI" : "STANDARD"), Color::Cyan);
        printColor("                 Total configs: " + std::to_string(selected.size()), Color::Cyan);
        printColor("============================================================\n", Color::Cyan);

        std::vector<std::pair<std::string, int>> scores;
        std::ostringstream report;

        for (size_t i = 0; i < selected.size(); ++i) {
            const auto& cfg = selected[i];
            printColor("------------------------------------------------------------", Color::DarkCyan);
            printColor("  [" + std::to_string(i + 1) + "/" + std::to_string(selected.size()) + "] " + cfg.name, Color::Yellow);
            printColor("------------------------------------------------------------", Color::DarkCyan);

            runCmd("pkill -9 -x nfqws2 2>/dev/null || true");
            runCmd(shellEscape((scriptsDir / "fw_clear.sh").string()));

            ParsedStrategy ps;
            if (!parseStrategyContent(cfg.content, ps)) {
                printRed("  > Failed to parse strategy. Skipping...");
                continue;
            }

            runCmd(shellEscape((scriptsDir / "fw_apply.sh").string()) + " " +
                   shellEscape(ps.nftTcpPorts) + " " + shellEscape(ps.nftUdpPorts) + " " +
                   (ps.youtubeWsActive ? "1" : "0") + " 200 0x40000000");

            std::ostringstream launch;
            launch << "EXEDIR=" << shellEscape(binDir.string()) << " "
                   << shellEscape((binDir / "nfqws2").string()) << " --daemon";
            for (const auto& a : ps.nfqwsArgs) launch << " " << shellEscape(a);
            launch << " >/dev/null 2>&1";
            runCmd(launch.str());
            std::this_thread::sleep_for(std::chrono::milliseconds(400));

            if (!isNfqwsRunning()) {
                printRed("  > Strategy failed to start (nfqws2 not running). Skipping...");
                continue;
            }

            int okCount = 0;
            if (!dpiMode) {
                std::vector<std::future<std::pair<std::string, int>>> futs;
                for (const auto& t : targets) {
                    futs.push_back(std::async(std::launch::async, [&, t]() {
                        std::ostringstream row;
                        int localOk = 0;
                        row << "  " << std::left << std::setw(static_cast<int>(maxNameLen)) << t.name << "   ";
                        if (!t.url.empty()) {
                            std::vector<std::pair<std::string, std::string>> checks = {
                                {"HTTP",   "--http1.1"},
                                {"TLS1.2", "--tlsv1.2 --tls-max 1.2"},
                                {"TLS1.3", "--tlsv1.3 --tls-max 1.3"}
                            };
                            for (const auto& [lbl, flg] : checks) {
                                auto r = runCmd("curl -q --noproxy '*' -I -s -m 4 --connect-timeout 2 -o /dev/null "
                                                "-w '%{http_code}' --show-error " + flg + " " + shellEscape(t.url) + " 2>&1");
                                if (r.code == 0) {
                                    row << " " << Color::Green << lbl << ":OK   " << Color::Reset;
                                    localOk++;
                                } else if (r.code == 35 || r.output.find("unsupported") != std::string::npos) {
                                    row << " " << Color::Yellow << lbl << ":UNSUP" << Color::Reset;
                                } else if (r.output.find("certificate") != std::string::npos || r.output.find("Could not resolve") != std::string::npos) {
                                    row << " " << Color::Red << lbl << ":SSL  " << Color::Reset;
                                } else {
                                    row << " " << Color::Red << lbl << ":ERROR" << Color::Reset;
                                }
                            }
                        }
                        auto pr = runCmd("ping -c 1 -W 1 " + shellEscape(t.pingHost) + " 2>/dev/null | grep -oE 'time=[0-9.]+ ms' | head -n1");
                        std::string ptxt = trim(pr.output);
                        if (ptxt.rfind("time=", 0) == 0) ptxt = ptxt.substr(5);
                        if (ptxt.empty()) ptxt = "Timeout";
                        row << " | Ping: " << (ptxt == "Timeout" ? Color::Yellow : Color::Cyan) << ptxt << Color::Reset;
                        return std::make_pair(row.str(), localOk);
                    }));
                }
                for (auto& f : futs) {
                    auto [lineStr, localOk] = f.get();
                    std::cout << lineStr << "\n";
                    okCount += localOk;
                }
            } else {
                fs::path payloadTmp = "/tmp/zapret_dpi_64k.bin";
                runCmd("dd if=/dev/urandom of=" + payloadTmp.string() + " bs=1024 count=64 status=none");
                for (const auto& host : {"www.youtube.com", "discord.com", "www.cloudflare.com"}) {
                    auto r = runCmd("curl -q --noproxy '*' --range 0-65535 -m 5 --connect-timeout 3 "
                                    "-w '%{http_code} %{size_upload} %{size_download} %{time_total}' -o /dev/null "
                                    "-X POST --data-binary @" + payloadTmp.string() + " -s --tlsv1.3 https://" + std::string(host));
                    if (r.code == 0) {
                        printGreen("  [OK] " + std::string(host) + " -> " + trim(r.output));
                        okCount++;
                    } else {
                        printYellow("  [FREEZE/ERR] " + std::string(host) + " (exit=" + std::to_string(r.code) + ")");
                    }
                }
                fs::remove(payloadTmp, ec);
            }

            scores.emplace_back(cfg.name, okCount);
            report << cfg.name << ": OK=" << okCount << "\n";
        }

        runCmd("pkill -9 -x nfqws2 2>/dev/null || true");
        runCmd(shellEscape((scriptsDir / "fw_clear.sh").string()));
        if (origIpset != "any" && fs::exists(tmpBak)) {
            fs::copy_file(tmpBak, listFile, fs::copy_options::overwrite_existing, ec);
            fs::remove(tmpBak, ec);
        }

        printColor("\n=== ANALYTICS ===", Color::Cyan);
        std::sort(scores.begin(), scores.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        for (const auto& [name, sc] : scores) {
            printYellow("  " + name + " : OK=" + std::to_string(sc));
        }
        if (!scores.empty()) {
            printGreen("\nBest strategy: " + scores.front().first);
        }

        fs::path resDir = utilsDir / "test results";
        fs::create_directories(resDir, ec);
        fs::path outFile = resDir / "latest_test_results.txt";
        writeFileText(outFile, report.str());
        printGreen("Results saved to " + outFile.string());
        pausePrompt();
    }

    void runMenu() {
        ensureUserLists();
        while (true) {
            clearScreen();
            std::string ipsetSt = getIpsetStatus();
            auto gf = loadGameFilter();
            auto yt = loadYoutubeWS();
            std::string updSt = getCheckUpdatesStatus();
            std::string curStrat = getInstalledStrategyName();

            std::cout << "\033]0;ZAPRET SERVICE MANAGER v" << LOCAL_VERSION << "\007";
            std::cout << "\n"
                      << "  ZAPRET SERVICE MANAGER v" << LOCAL_VERSION << "\n";
            if (!curStrat.empty()) std::cout << "  Strategy: " << curStrat << "\n";
            else std::cout << "\n";
            std::cout << "  ----------------------------------------\n\n"
                      << "  :: SERVICE\n"
                      << "     1. " << (isServiceInstalled() ? "Reinstall Service" : "Install Service") << "\n"
                      << "     2. Remove Services\n"
                      << "     3. Check Status\n\n"
                      << "  :: SETTINGS\n"
                      << "     4. Game Filter            [" << gf.status << "]\n"
                      << "     5. IPSet Filter           [" << ipsetSt << "]\n"
                      << "     6. Auto-Update Check      [" << updSt << "]\n"
                      << "     7. YouTube WS             [" << yt.mode << "]\n"
                      << "     8. Replace Active Fakes\n\n"
                      << "  :: UPDATES\n"
                      << "     9. Update IPSet List\n"
                      << "     10. Update Hosts File\n"
                      << "     11. Check for Updates\n\n"
                      << "  :: TOOLS\n"
                      << "     12. Run Diagnostics\n"
                      << "     13. Run Tests\n\n"
                      << "  ----------------------------------------\n"
                      << "     0. Exit\n\n"
                      << "   Select option (0-13): " << std::flush;

            std::string ch;
            if (!std::getline(std::cin, ch)) break;
            ch = trim(ch);

            if (ch == "1")       actionServiceInstall();
            else if (ch == "2")  actionServiceRemove();
            else if (ch == "3")  actionServiceStatus();
            else if (ch == "4")  actionGameFilter();
            else if (ch == "5")  actionIpsetSwitch();
            else if (ch == "6")  actionCheckUpdatesSwitch();
            else if (ch == "7")  actionYoutubeWSSwitch();
            else if (ch == "8")  actionReplaceActiveFakes();
            else if (ch == "9")  actionIpsetUpdate();
            else if (ch == "10") actionHostsUpdate();
            else if (ch == "11") actionCheckUpdates(false);
            else if (ch == "12") actionDiagnostics();
            else if (ch == "13") actionRunTests();
            else if (ch == "0")  break;
        }
    }
};

int main(int argc, char* argv[]) {
    fs::path root = fs::current_path();
    std::string mode;
    std::string argStrat;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--root" && i + 1 < argc) root = argv[++i];
        else if (a == "--init-env") mode = "init-env";
        else if (a == "--list-strategies") mode = "list";
        else if (a == "--emit-env" && i + 1 < argc) { mode = "emit-env"; argStrat = argv[++i]; }
        else if (a == "check_updates") mode = "check_updates";
    }

    ZapretManager mgr(root);
    if (mode == "init-env") {
        mgr.ensureUserLists();
        return 0;
    }
    if (mode == "list") {
        for (const auto& s : mgr.listStrategies()) std::cout << s.name << "\n";
        return 0;
    }
    if (mode == "emit-env") {
        mgr.ensureUserLists();
        return mgr.emitEnvForShell(argStrat);
    }
    if (mode == "check_updates") {
        mgr.actionCheckUpdates(true);
        return 0;
    }

    mgr.runMenu();
    return 0;
}
