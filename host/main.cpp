#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <cstdlib>
#include <algorithm>
#include <ctime>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#include <windows.h>
#else
#include <memory>
#include <stdexcept>
#include <array>
#include <unistd.h>
#include <limits.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#endif
#include <cstdint>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

using namespace std;

void logDebug(const string& msg) {
#ifdef _WIN32
    const char* tempEnv = getenv("TEMP");
    string tempDir = tempEnv ? tempEnv : "C:\\Temp";
    string logPath = tempDir + "\\pratibimb_log.txt";
#else
    string logPath = "/tmp/pratibimb_log.txt";
#endif
    ofstream logFile(logPath, ios::app);
    logFile << msg << "\n";
    logFile.close();
}

void sendMessage(const string& jsonResponse) {
    uint32_t len = static_cast<uint32_t>(jsonResponse.length());
    cout.write(reinterpret_cast<const char*>(&len), 4);
    cout.write(jsonResponse.c_str(), len);
    cout.flush();
    logDebug("[SUCCESS] Sent chunk to browser. Length: " + to_string(len));
}

string getExecutableDir() {
#ifdef _WIN32
    char buffer[MAX_PATH];
    GetModuleFileNameA(NULL, buffer, MAX_PATH);
    string path(buffer);
    return path.substr(0, path.find_last_of("\\/"));
#else
    char buffer[PATH_MAX];
    ssize_t count = readlink("/proc/self/exe", buffer, PATH_MAX);
    string path(buffer, (count > 0) ? count : 0);
    return path.substr(0, path.find_last_of("\\/"));
#endif
}

string getWallpapersDir() {
    string exeDir = getExecutableDir();
#ifdef _WIN32
    return exeDir + "\\..\\wallpapers";
#else
    return exeDir + "/../wallpapers";
#endif
}

#ifndef _WIN32
string trimWhitespace(const string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

string urlDecode(const string& s) {
    string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            auto hexVal = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
                if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
                return -1;
            };
            int hi = hexVal(s[i + 1]);
            int lo = hexVal(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

string stripFileUri(string path) {
    path = trimWhitespace(path);
    if (path.size() >= 2 &&
        ((path.front() == '\'' && path.back() == '\'') ||
         (path.front() == '"' && path.back() == '"'))) {
        path = path.substr(1, path.length() - 2);
    }
    if (path.rfind("file://", 0) == 0) {
        path = urlDecode(path.substr(7));
    }
    return trimWhitespace(path);
}

string shellQuote(const string& s) {
    string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

bool fileExists(const string& path) {
    if (path.empty()) return false;
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool isDirectory(const string& path) {
    if (path.empty()) return false;
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

string canonicalPath(const string& path) {
    char buf[PATH_MAX];
    if (realpath(path.c_str(), buf) != nullptr) {
        return string(buf);
    }
    return path;
}

bool commandExists(const string& cmd) {
    string check = "command -v " + shellQuote(cmd) + " >/dev/null 2>&1";
    return system(check.c_str()) == 0;
}

string execRaw(const char* cmd) {
    std::array<char, 256> buffer;
    string result;
    std::unique_ptr<FILE, decltype(&pclose)> pipe(popen(cmd, "r"), pclose);
    if (!pipe) return "";
    while (fgets(buffer.data(), buffer.size(), pipe.get()) != nullptr) {
        result += buffer.data();
    }
    return trimWhitespace(result);
}

string exec(const char* cmd) {
    return stripFileUri(execRaw(cmd));
}

bool execBinary(const string& cmd, vector<unsigned char>& out) {
    out.clear();
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return false;
    std::array<unsigned char, 8192> buf;
    size_t n = 0;
    while ((n = fread(buf.data(), 1, buf.size(), pipe)) > 0) {
        out.insert(out.end(), buf.data(), buf.data() + n);
    }
    int status = pclose(pipe);
    return status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0 && !out.empty();
}

string getHomeDir() {
    const char* home = getenv("HOME");
    return home ? string(home) : "";
}

string getXdgConfigHome() {
    const char* xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) return string(xdg);
    string home = getHomeDir();
    return home.empty() ? "" : home + "/.config";
}

string readIniKey(const string& filePath, const string& sectionHeader, const string& key) {
    ifstream f(filePath);
    if (!f) return "";
    string line;
    bool inSection = sectionHeader.empty();
    string prefix = key + "=";
    while (getline(f, line)) {
        string trimmed = trimWhitespace(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';') continue;
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            inSection = (trimmed == sectionHeader);
            continue;
        }
        if (inSection && trimmed.rfind(prefix, 0) == 0) {
            return trimWhitespace(trimmed.substr(prefix.size()));
        }
    }
    return "";
}

string findBestImageInDir(const string& dirPath) {
    DIR* dir = opendir(dirPath.c_str());
    if (!dir) return "";
    vector<string> candidates;
    struct dirent* entry;
    while ((entry = readdir(dir)) != nullptr) {
        string name = entry->d_name;
        if (name == "." || name == "..") continue;
        string full = dirPath + "/" + name;
        if (!fileExists(full)) continue;
        string lower = name;
        for (auto& c : lower) c = tolower(static_cast<unsigned char>(c));
        if (lower.size() >= 4) {
            string ext4 = lower.substr(lower.size() - 4);
            string ext5 = lower.size() >= 5 ? lower.substr(lower.size() - 5) : "";
            if (ext4 == ".jpg" || ext4 == ".png" || ext4 == ".jxl" || ext4 == ".gif" ||
                ext4 == ".bmp" || ext5 == ".jpeg" || ext5 == ".webp" || ext5 == ".avif") {
                candidates.push_back(full);
            }
        }
    }
    closedir(dir);
    if (candidates.empty()) return "";

    for (const char* pref : {"1920x1080", "2560x1440", "3840x2160", "5120x2880"}) {
        string marker = string("/") + pref + ".";
        for (const string& c : candidates) {
            if (c.find(marker) != string::npos) return canonicalPath(c);
        }
    }
    sort(candidates.begin(), candidates.end());
    return canonicalPath(candidates.back());
}

string getKdeTool(const vector<string>& names) {
    for (const auto& name : names) {
        if (commandExists(name)) return name;
    }
    return "";
}

bool isKdeDarkTheme() {
    string kread = getKdeTool({"kreadconfig6", "kreadconfig5"});
    string colorScheme;
    string lookAndFeel;
    if (!kread.empty()) {
        colorScheme = execRaw((kread + " --file kdeglobals --group General --key ColorScheme 2>/dev/null").c_str());
        lookAndFeel = execRaw((kread + " --file kdeglobals --group KDE --key LookAndFeelPackage 2>/dev/null").c_str());
    } else {
        string cfg = getXdgConfigHome() + "/kdeglobals";
        colorScheme = readIniKey(cfg, "[General]", "ColorScheme");
        lookAndFeel = readIniKey(cfg, "[KDE]", "LookAndFeelPackage");
    }
    string combined = colorScheme + " " + lookAndFeel;
    for (auto& c : combined) c = tolower(static_cast<unsigned char>(c));
    return combined.find("dark") != string::npos;
}

string resolveKdeWallpaperPath(string path) {
    path = stripFileUri(path);
    if (path.empty()) return "";

    if (path[0] != '/') {
        string home = getHomeDir();
        vector<string> searchRoots;
        if (!home.empty()) searchRoots.push_back(home + "/.local/share/wallpapers/" + path);
        searchRoots.push_back("/usr/share/wallpapers/" + path);
        for (const auto& candidate : searchRoots) {
            if (fileExists(candidate) || isDirectory(candidate)) {
                path = candidate;
                break;
            }
        }
    }

    if (isDirectory(path)) {
        bool dark = isKdeDarkTheme();
        vector<string> subdirs;
        if (dark) subdirs.push_back(path + "/contents/images_dark");
        subdirs.push_back(path + "/contents/images");
        if (!dark) subdirs.push_back(path + "/contents/images_dark");
        subdirs.push_back(path);

        for (const auto& sub : subdirs) {
            if (isDirectory(sub)) {
                string found = findBestImageInDir(sub);
                if (!found.empty()) return found;
            }
        }
        return "";
    }

    return fileExists(path) ? canonicalPath(path) : path;
}

string getKdeWallpaperPath() {
    string qdbusTool = getKdeTool({"qdbus-qt6", "qdbus6", "qdbus", "qdbus-qt5"});
    if (!qdbusTool.empty()) {
        string dbusOut = execRaw((qdbusTool + " org.kde.plasmashell /PlasmaShell org.kde.PlasmaShell.wallpaper 0 2>/dev/null").c_str());
        istringstream iss(dbusOut);
        string line;
        while (getline(iss, line)) {
            if (line.rfind("Image:", 0) == 0) {
                string val = stripFileUri(line.substr(6));
                if (!val.empty()) {
                    string resolved = resolveKdeWallpaperPath(val);
                    if (fileExists(resolved)) return resolved;
                }
            }
        }
    }

    string kread = getKdeTool({"kreadconfig6", "kreadconfig5"});
    if (!kread.empty()) {
        string path = execRaw((kread + " --file plasma-org.kde.plasma.desktop-appletsrc --group Containments --group 1 --group Wallpaper --group org.kde.image --group General --key Image 2>/dev/null").c_str());
        string resolved = resolveKdeWallpaperPath(path);
        if (fileExists(resolved)) return resolved;
    }

    string appletsRc = getXdgConfigHome() + "/plasma-org.kde.plasma.desktop-appletsrc";
    ifstream af(appletsRc);
    if (af) {
        string line;
        bool inWallpaperGeneral = false;
        string anyImage;
        while (getline(af, line)) {
            string trimmed = trimWhitespace(line);
            if (!trimmed.empty() && trimmed.front() == '[' && trimmed.back() == ']') {
                inWallpaperGeneral = (trimmed.find("[Wallpaper][org.kde.image][General]") != string::npos);
                continue;
            }
            if (trimmed.rfind("Image=", 0) == 0) {
                string val = trimWhitespace(trimmed.substr(6));
                if (!val.empty()) {
                    if (inWallpaperGeneral) {
                        string resolved = resolveKdeWallpaperPath(val);
                        if (fileExists(resolved)) return resolved;
                    }
                    if (anyImage.empty()) anyImage = val;
                }
            }
        }
        if (!anyImage.empty()) {
            string resolved = resolveKdeWallpaperPath(anyImage);
            if (fileExists(resolved)) return resolved;
        }
    }

    string lookAndFeel;
    if (!kread.empty()) {
        lookAndFeel = execRaw((kread + " --file kdeglobals --group KDE --key LookAndFeelPackage 2>/dev/null").c_str());
    }
    if (lookAndFeel.empty()) {
        lookAndFeel = readIniKey(getXdgConfigHome() + "/kdeglobals", "[KDE]", "LookAndFeelPackage");
    }
    if (!lookAndFeel.empty()) {
        string home = getHomeDir();
        vector<string> lafDefaults;
        if (!home.empty()) lafDefaults.push_back(home + "/.local/share/plasma/look-and-feel/" + lookAndFeel + "/contents/defaults");
        lafDefaults.push_back("/usr/share/plasma/look-and-feel/" + lookAndFeel + "/contents/defaults");
        for (const auto& defPath : lafDefaults) {
            string img = readIniKey(defPath, "[Wallpaper]", "Image");
            if (!img.empty()) {
                string resolved = resolveKdeWallpaperPath(img);
                if (fileExists(resolved)) return resolved;
            }
        }
    }

    string fallbackDefault = resolveKdeWallpaperPath("Default");
    if (fileExists(fallbackDefault)) return fallbackDefault;

    return "";
}

string resolveGnomeXmlWallpaper(const string& xmlPath) {
    ifstream xf(xmlPath);
    if (!xf) return "";
    string content((istreambuf_iterator<char>(xf)), istreambuf_iterator<char>());
    vector<string> files;
    size_t pos = 0;
    while ((pos = content.find("<file>", pos)) != string::npos) {
        size_t start = pos + 6;
        size_t end = content.find("</file>", start);
        if (end == string::npos) break;
        string candidate = stripFileUri(content.substr(start, end - start));
        if (fileExists(candidate)) files.push_back(candidate);
        pos = end + 7;
    }
    if (files.empty()) return "";
    if (files.size() >= 2) {
        time_t now = time(nullptr);
        struct tm* lt = localtime(&now);
        bool isNight = (lt && (lt->tm_hour >= 18 || lt->tm_hour < 6));
        return isNight ? files.back() : files.front();
    }
    return files.front();
}

string getGnomeWallpaperPath() {
    string colorScheme = execRaw("gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null");
    bool preferDark = (colorScheme.find("prefer-dark") != string::npos);

    vector<string> keys = preferDark
        ? vector<string>{"picture-uri-dark", "picture-uri"}
        : vector<string>{"picture-uri", "picture-uri-dark"};

    for (const auto& key : keys) {
        string cmd = "gsettings get org.gnome.desktop.background " + key + " 2>/dev/null";
        string path = exec(cmd.c_str());
        if (path.empty()) continue;
        if (path.size() >= 4 && path.substr(path.size() - 4) == ".xml") {
            string fromXml = resolveGnomeXmlWallpaper(path);
            if (!fromXml.empty()) return fromXml;
        }
        if (fileExists(path)) return path;
    }
    return "";
}

string getLinuxWallpaperPath() {
    const char* desktop = getenv("XDG_CURRENT_DESKTOP");
    string desktopStr = desktop ? desktop : "";
    string path;

    if (desktopStr.find("GNOME") != string::npos || desktopStr.find("Unity") != string::npos || desktopStr.find("Pantheon") != string::npos || desktopStr.find("Budgie") != string::npos) {
        path = getGnomeWallpaperPath();
    } else if (desktopStr.find("KDE") != string::npos) {
        path = getKdeWallpaperPath();
    } else if (desktopStr.find("XFCE") != string::npos) {
        path = exec("xfconf-query -c xfce4-desktop -p /backdrop/screen0/monitor0/workspace0/last-image 2>/dev/null");
    } else if (desktopStr.find("MATE") != string::npos) {
        path = exec("gsettings get org.mate.background picture-filename 2>/dev/null");
    } else if (desktopStr.find("Cinnamon") != string::npos || desktopStr.find("X-Cinnamon") != string::npos) {
        path = exec("gsettings get org.cinnamon.desktop.background picture-uri 2>/dev/null");
    }

    if (!path.empty() && fileExists(path)) {
        return path;
    }

    string currentFile = getExecutableDir() + "/../current_wallpaper.txt";
    ifstream cf(currentFile);
    if (cf) {
        string cached;
        getline(cf, cached);
        cached = trimWhitespace(cached);
        if (!cached.empty() && fileExists(cached)) return cached;
    }

    return path;
}

void setLinuxWallpaper(const string& rawPath) {
    string path = canonicalPath(rawPath);
    const char* desktop = getenv("XDG_CURRENT_DESKTOP");
    string desktopStr = desktop ? desktop : "";

    string currentFile = getExecutableDir() + "/../current_wallpaper.txt";
    ofstream cf(currentFile);
    if (cf) cf << path;

    string uri = "file://" + path;
    if (desktopStr.find("GNOME") != string::npos || desktopStr.find("Unity") != string::npos || desktopStr.find("Pantheon") != string::npos || desktopStr.find("Budgie") != string::npos) {
        exec(("gsettings set org.gnome.desktop.background picture-uri-dark " + shellQuote(uri)).c_str());
        exec(("gsettings set org.gnome.desktop.background picture-uri " + shellQuote(uri)).c_str());
    } else if (desktopStr.find("KDE") != string::npos) {
        bool applied = false;
        if (commandExists("plasma-apply-wallpaperimage")) {
            string cmd = "plasma-apply-wallpaperimage " + shellQuote(path) + " >/dev/null 2>&1";
            applied = (system(cmd.c_str()) == 0);
        }
        if (!applied) {
            string qdbusTool = getKdeTool({"qdbus-qt6", "qdbus6", "qdbus", "qdbus-qt5"});
            if (!qdbusTool.empty()) {
                string js = "var Desktops = desktops(); for (var i=0;i<Desktops.length;i++) { var d = Desktops[i]; d.wallpaperPlugin = 'org.kde.image'; d.currentConfigGroup = ['Wallpaper', 'org.kde.image', 'General']; d.writeConfig('Image', " + shellQuote(uri) + "); }";
                string cmd = qdbusTool + " org.kde.plasmashell /PlasmaShell org.kde.PlasmaShell.evaluateScript " + shellQuote(js) + " >/dev/null 2>&1";
                int ret = system(cmd.c_str());
                (void)ret;
            }
        }
    } else if (desktopStr.find("Cinnamon") != string::npos || desktopStr.find("X-Cinnamon") != string::npos) {
        exec(("gsettings set org.cinnamon.desktop.background picture-uri " + shellQuote(uri)).c_str());
    } else if (desktopStr.find("MATE") != string::npos) {
        exec(("gsettings set org.mate.background picture-filename " + shellQuote(path)).c_str());
    } else if (desktopStr.find("XFCE") != string::npos) {
        exec(("xfconf-query -c xfce4-desktop -p /backdrop/screen0/monitor0/workspace0/last-image -s " + shellQuote(path)).c_str());
    }
}
#else
string getWindowsWallpaperPath() {
    string currentFile = getExecutableDir() + "\\..\\current_wallpaper.txt";
    ifstream cf(currentFile);
    if (cf) {
        string path;
        getline(cf, path);
        if (!path.empty()) return path;
    }

    char path[MAX_PATH];
    DWORD pathSize = sizeof(path);
    HKEY hKey;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Control Panel\\Desktop", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        if (RegQueryValueExA(hKey, "Wallpaper", NULL, NULL, (LPBYTE)path, &pathSize) == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return string(path);
        }
        RegCloseKey(hKey);
    }
    
    const char* appDataEnv = getenv("APPDATA");
    string appData = appDataEnv ? appDataEnv : "";
    return appData + "\\Microsoft\\Windows\\Themes\\TranscodedWallpaper";
}

void setWindowsWallpaper(const string& path) {
    string currentFile = getExecutableDir() + "\\..\\current_wallpaper.txt";
    ofstream cf(currentFile);
    if (cf) cf << path;

    SystemParametersInfoA(SPI_SETDESKWALLPAPER, 0, (void*)path.c_str(), SPIF_UPDATEINIFILE | SPIF_SENDWININICHANGE);
}
#endif

static const string base64_chars = 
             "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
             "abcdefghijklmnopqrstuvwxyz"
             "0123456789+/";

string base64_encode(const vector<unsigned char>& buf) {
    string ret;
    int i = 0, j = 0;
    unsigned char char_array_3[3], char_array_4[4];
    for (size_t n = 0; n < buf.size(); n++) {
        char_array_3[i++] = buf[n];
        if (i == 3) {
            char_array_4[0] = (char_array_3[0] & 0xfc) >> 2;
            char_array_4[1] = ((char_array_3[0] & 0x03) << 4) + ((char_array_3[1] & 0xf0) >> 4);
            char_array_4[2] = ((char_array_3[1] & 0x0f) << 2) + ((char_array_3[2] & 0xc0) >> 6);
            char_array_4[3] = char_array_3[2] & 0x3f;
            for (i = 0; (i < 4); i++) ret += base64_chars[char_array_4[i]];
            i = 0;
        }
    }
    if (i) {
        for (j = i; j < 3; j++) char_array_3[j] = '\0';
        char_array_4[0] = (char_array_3[0] & 0xfc) >> 2;
        char_array_4[1] = ((char_array_3[0] & 0x03) << 4) + ((char_array_3[1] & 0xf0) >> 4);
        char_array_4[2] = ((char_array_3[1] & 0x0f) << 2) + ((char_array_3[2] & 0xc0) >> 6);
        for (j = 0; (j < i + 1); j++) ret += base64_chars[char_array_4[j]];
        while ((i++ < 3)) ret += '=';
    }
    return ret;
}

void stbi_write_mem(void *context, void *data, int size) {
    vector<unsigned char> *buf = static_cast<vector<unsigned char> *>(context);
    unsigned char *ptr = static_cast<unsigned char *>(data);
    buf->insert(buf->end(), ptr, ptr + size);
}

string extractJsonValue(const string& json, const string& key) {
    size_t keyPos = json.find("\"" + key + "\"");
    if (keyPos == string::npos) {
        keyPos = json.find(key + "\""); // check without starting quote sometimes JS sends {action: "..."}
        if (keyPos == string::npos) return "";
    }
    size_t colonPos = json.find(":", keyPos);
    if (colonPos == string::npos) return "";
    size_t quoteStart = json.find("\"", colonPos);
    if (quoteStart == string::npos) return "";
    size_t quoteEnd = json.find("\"", quoteStart + 1);
    if (quoteEnd == string::npos) return "";
    return json.substr(quoteStart + 1, quoteEnd - quoteStart - 1);
}

void processGetWallpaper(const string& wallpaperPath, const string& requestedFilename = "") {
    if (wallpaperPath.empty()) {
        logDebug("[ERROR] Empty wallpaper path.");
        sendMessage("{\"chunk\": \"\", \"done\": true, \"error\": \"not_found\"}");
        return;
    }
    ifstream file(wallpaperPath, ios::binary);
    if (!file) {
        logDebug("[ERROR] Could not find Wallpaper at path: " + wallpaperPath);
        sendMessage("{\"chunk\": \"\", \"done\": true, \"error\": \"not_found\"}");
        return;
    }

    vector<unsigned char> buffer((istreambuf_iterator<char>(file)), istreambuf_iterator<char>());
    file.close(); 
    logDebug("[STEP 5] Wallpaper loaded into memory. Size: " + to_string(buffer.size()));
    
    bool isGif = false;
    string mimeType = "image/jpeg";
    if (wallpaperPath.length() >= 4) {
        string ext = wallpaperPath.substr(wallpaperPath.length() - 4);
        for(auto& c : ext) c = tolower(c);
        if (ext == ".gif") {
            isGif = true;
            mimeType = "image/gif";
        }
    }
    if (buffer.size() >= 6 && buffer[0] == 'G' && buffer[1] == 'I' && buffer[2] == 'F') {
        isGif = true;
        mimeType = "image/gif";
    }

    string base64Image;
    if (isGif) {
        logDebug("[STEP 6] GIF detected. Skipping JPEG compression.");
        base64Image = base64_encode(buffer);
    } else {
        int width, height, channels;
        unsigned char* pixels = stbi_load_from_memory(buffer.data(), buffer.size(), &width, &height, &channels, 3);
        if (pixels) {
            logDebug("[STEP 6] Image parsed by STB. Encoding to JPG...");
            vector<unsigned char> compressed_buffer;
            stbi_write_jpg_to_func(stbi_write_mem, &compressed_buffer, width, height, 3, pixels, 80);
            stbi_image_free(pixels);
            base64Image = base64_encode(compressed_buffer);
        } else {
#ifndef _WIN32
            vector<unsigned char> converted;
            bool ok = false;
            if (commandExists("magick")) {
                ok = execBinary("magick " + shellQuote(wallpaperPath) + " -resize '3840x2160>' -quality 82 jpg:- 2>/dev/null", converted);
            }
            if (!ok && commandExists("ffmpeg")) {
                ok = execBinary("ffmpeg -v error -i " + shellQuote(wallpaperPath) + " -frames:v 1 -f image2 -c:v mjpeg -q:v 3 pipe:1 2>/dev/null", converted);
            }
            if (ok) {
                logDebug("[STEP 6] Converted image via external tool to JPG. Size: " + to_string(converted.size()));
                base64Image = base64_encode(converted);
            } else {
                logDebug("[WARNING] STB and external converters failed. Falling back to raw base64.");
                base64Image = base64_encode(buffer);
            }
#else
            logDebug("[WARNING] STB failed to parse image. Falling back to raw base64.");
            base64Image = base64_encode(buffer);
#endif
        }
    }

    logDebug("[STEP 7] Base64 encoding complete. Total string length: " + to_string(base64Image.length()));

    size_t chunkSize = 500000; 
    for (size_t i = 0; i < base64Image.length(); i += chunkSize) {
        string chunk = base64Image.substr(i, chunkSize);
        bool isDone = (i + chunkSize >= base64Image.length());
        
        string jsonResponse = "{\"chunk\": \"" + chunk + "\", \"done\": " + (isDone ? "true" : "false") + ", \"mime\": \"" + mimeType + "\"";
        if (!requestedFilename.empty()) {
            jsonResponse += ", \"filename\": \"" + requestedFilename + "\"";
        }
        jsonResponse += "}";
        sendMessage(jsonResponse);
    }
}

void processListWallpapers() {
    string wDir = getWallpapersDir();
    vector<string> files;
    
#ifdef _WIN32
    WIN32_FIND_DATAA findData;
    HANDLE hFind = FindFirstFileA((wDir + "\\*").c_str(), &findData);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            string name = findData.cFileName;
            if (name != "." && name != "..") files.push_back(name);
        } while (FindNextFileA(hFind, &findData));
        FindClose(hFind);
    }
#else
    DIR* dir = opendir(wDir.c_str());
    if (dir != nullptr) {
        struct dirent* entry;
        while ((entry = readdir(dir)) != nullptr) {
            string name = entry->d_name;
            if (name != "." && name != "..") files.push_back(name);
        }
        closedir(dir);
    }
#endif

    string jsonResponse = "{\"action\": \"list_wallpapers\", \"files\": [";
    for (size_t i = 0; i < files.size(); i++) {
        jsonResponse += "\"" + files[i] + "\"";
        if (i < files.size() - 1) jsonResponse += ", ";
    }
    jsonResponse += "]}";
    sendMessage(jsonResponse);
}

int main() {
    logDebug("=====================================");
    logDebug("[STEP 1] Host Executable Launched by Browser!");

#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    uint32_t length = 0;
    
    logDebug("[STEP 2] Waiting for JavaScript to send a message...");
    
    while (cin.read(reinterpret_cast<char*>(&length), 4)) {
        if (length == 0) continue;

        vector<char> msgBuf(length + 1);
        cin.read(msgBuf.data(), length);
        msgBuf[length] = '\0';
        string msg(msgBuf.data());
        logDebug("[STEP 4] Read payload from JS: " + msg);

        string action = extractJsonValue(msg, "action");
        if (action.empty()) action = extractJsonValue(msg, "text"); // fallback

        if (action == "get_wallpaper") {
#ifdef _WIN32
            string wallpaperPath = getWindowsWallpaperPath();
#else
            string wallpaperPath = getLinuxWallpaperPath();
#endif
            processGetWallpaper(wallpaperPath);
        } else if (action == "list_wallpapers") {
            processListWallpapers();
        } else if (action == "set_wallpaper") {
            string filename = extractJsonValue(msg, "filename");
            string wDir = getWallpapersDir();
#ifdef _WIN32
            string fullPath = wDir + "\\" + filename;
            setWindowsWallpaper(fullPath);
#else
            string fullPath = wDir + "/" + filename;
            setLinuxWallpaper(fullPath);
#endif
            processGetWallpaper(fullPath);
        } else if (action == "get_preview") {
            string filename = extractJsonValue(msg, "filename");
            string wDir = getWallpapersDir();
#ifdef _WIN32
            string fullPath = wDir + "\\" + filename;
#else
            string fullPath = wDir + "/" + filename;
#endif
            processGetWallpaper(fullPath, filename);
        } else if (action == "open_folder") {
            string wDir = getWallpapersDir();
#ifdef _WIN32
            string cmd = "explorer \"" + wDir + "\"";
            int ret = system(cmd.c_str());
            (void)ret;
#else
            string cmd = "xdg-open \"" + wDir + "\" > /dev/null 2>&1 &";
            int ret = system(cmd.c_str());
            (void)ret;
#endif
            sendMessage("{\"action\": \"open_folder\", \"status\": \"success\"}");
        }
    }

    logDebug("[FATAL] cin.read() failed. Browser closed the connection.");
    return 0;
}
