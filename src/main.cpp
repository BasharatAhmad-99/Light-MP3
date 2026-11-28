#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cwchar>
#include <filesystem>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

// ---------------------------------------------------------------------------
// Control and menu IDs
// ---------------------------------------------------------------------------
#define IDC_OPEN        1001
#define IDC_PLAY        1002
#define IDC_STOP        1003
#define IDC_PREV        1004
#define IDC_NEXT        1005
#define IDC_SEEK        1010
#define IDC_VOLUME      1011
#define IDC_PLAYLIST    1020
#define IDC_URL         1030
#define IDC_DOWNLOAD    1031
#define IDC_STATUS      1040
#define IDC_TIME        1041

#define IDM_OPEN        2001
#define IDM_EXIT        2002
#define IDM_PLAY        2003
#define IDM_STOP        2004
#define IDM_PREV        2005
#define IDM_NEXT        2006
#define IDM_REPEAT      2010
#define IDM_SHUFFLE     2011

static constexpr UINT WM_APP_DOWNLOAD_DONE = WM_APP + 1;
static constexpr UINT_PTR TIMER_UI = 1;

// ---------------------------------------------------------------------------
// Globals
// ---------------------------------------------------------------------------
HINSTANCE g_hInst = nullptr;

HWND g_hOpen = nullptr;
HWND g_hPlay = nullptr;
HWND g_hStop = nullptr;
HWND g_hPrev = nullptr;
HWND g_hNext = nullptr;
HWND g_hSeek = nullptr;
HWND g_hVolume = nullptr;
HWND g_hVolLabel = nullptr;
HWND g_hTime = nullptr;
HWND g_hPlaylist = nullptr;
HWND g_hUrlLabel = nullptr;
HWND g_hUrl = nullptr;
HWND g_hDownload = nullptr;
HWND g_hStatus = nullptr;

HFONT g_font = nullptr;

ma_engine g_engine{};
ma_sound g_sound{};

bool g_audioReady = false;
bool g_soundReady = false;
bool g_playing = false;
bool g_seeking = false;
bool g_repeat = false;
bool g_shuffle = false;

float g_volume = 0.8f;
float g_duration = 0.0f;
int g_current = -1;

std::vector<std::wstring> g_playlist;
std::wstring g_appDir;
std::wstring g_musicDir;

std::atomic<bool> g_downloading{false};

struct DownloadResult
{
    bool ok = false;
    std::wstring path;
    std::wstring message;
    std::wstring log;
};

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
std::wstring GetAppDir()
{
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::filesystem::path(std::wstring(buf, n)).parent_path().wstring();
}

std::wstring GetMusicDir()
{
    wchar_t path[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_MYMUSIC, nullptr,
                                   SHGFP_TYPE_CURRENT, path)))
    {
        return path;
    }
    return g_appDir;
}

std::wstring GetText(HWND hwnd)
{
    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0)
        return {};

    std::wstring s(len + 1, L'\0');
    GetWindowTextW(hwnd, s.data(), len + 1);
    s.resize(len);
    return s;
}

void Trim(std::wstring& s)
{
    size_t first = s.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos)
    {
        s.clear();
        return;
    }

    size_t last = s.find_last_not_of(L" \t\r\n");
    s = s.substr(first, last - first + 1);
}

std::wstring Quote(const std::wstring& s)
{
    return L"\"" + s + L"\"";
}

std::wstring Utf8ToWide(const std::string& s)
{
    if (s.empty())
        return {};

    int size = MultiByteToWideChar(CP_UTF8, 0, s.data(),
                                   static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        out.data(), size);
    return out;
}

std::wstring FormatTime(float seconds)
{
    if (seconds < 0.0f)
        seconds = 0.0f;

    int total = static_cast<int>(seconds + 0.5f);
    wchar_t buf[32]{};
    swprintf_s(buf, L"%02d:%02d", total / 60, total % 60);
    return buf;
}

std::wstring Truncate(std::wstring s, size_t maxLen)
{
    if (s.size() > maxLen)
    {
        s.resize(maxLen);
        s += L"\n...";
    }
    return s;
}

bool IsAudioFile(const std::wstring& path)
{
    std::wstring ext = std::filesystem::path(path).extension().wstring();
    return _wcsicmp(ext.c_str(), L".mp3") == 0 ||
           _wcsicmp(ext.c_str(), L".wav") == 0 ||
           _wcsicmp(ext.c_str(), L".flac") == 0 ||
           _wcsicmp(ext.c_str(), L".ogg") == 0;
}

// ---------------------------------------------------------------------------
// Audio
// ---------------------------------------------------------------------------
bool InitAudio()
{
    ma_result result = ma_engine_init(nullptr, &g_engine);
    g_audioReady = (result == MA_SUCCESS);
    return g_audioReady;
}

void ShutdownAudio()
{
    if (g_soundReady)
    {
        ma_sound_uninit(&g_sound);
        g_soundReady = false;
    }

    if (g_audioReady)
    {
        ma_engine_uninit(&g_engine);
        g_audioReady = false;
    }
}

void UpdatePlayButton()
{
    SetWindowTextW(g_hPlay, g_playing ? L"Pause" : L"Play");
}

void SetStatus(const std::wstring& text)
{
    SetWindowTextW(g_hStatus, text.c_str());
}

void SetTimeText(float current, float duration)
{
    std::wstring text = FormatTime(current) + L" / " + FormatTime(duration);
    SetWindowTextW(g_hTime, text.c_str());
}

void LoadTrack(int index, bool play)
{
    if (index < 0 || index >= static_cast<int>(g_playlist.size()))
        return;

    if (g_soundReady)
    {
        ma_sound_uninit(&g_sound);
        g_soundReady = false;
    }

    g_current = index;
    g_duration = 0.0f;
    g_playing = false;

    ma_result result = ma_sound_init_from_file_w(
        &g_engine,
        g_playlist[index].c_str(),
        MA_SOUND_FLAG_STREAM,
        nullptr,
        nullptr,
        &g_sound);

    if (result != MA_SUCCESS)
    {
        std::wstring name =
            std::filesystem::path(g_playlist[index]).filename().wstring();
        SetStatus(L"Cannot open: " + name);
        UpdatePlayButton();
        return;
    }

    g_soundReady = true;
    ma_sound_set_volume(&g_sound, g_volume);
    ma_sound_get_length_in_seconds(&g_sound, &g_duration);

    if (play)
    {
        ma_sound_start(&g_sound);
        g_playing = true;
    }

    SendMessageW(g_hPlaylist, LB_SETCURSEL, index, 0);

    std::wstring name =
        std::filesystem::path(g_playlist[index]).filename().wstring();
    SetStatus((play ? L"Playing: " : L"Loaded: ") + name);
    UpdatePlayButton();
}

void TogglePlay()
{
    if (g_playlist.empty())
        return;

    if (!g_soundReady)
    {
        LoadTrack(g_current >= 0 ? g_current : 0, true);
        return;
    }

    if (ma_sound_is_playing(&g_sound))
    {
        ma_sound_stop(&g_sound);
        g_playing = false;
    }
    else
    {
        if (ma_sound_at_end(&g_sound))
            ma_sound_seek_to_second(&g_sound, 0.0f);

        ma_sound_start(&g_sound);
        g_playing = true;
    }

    UpdatePlayButton();
}

void StopPlayback()
{
    if (g_soundReady)
    {
        ma_sound_stop(&g_sound);
        ma_sound_seek_to_second(&g_sound, 0.0f);
    }

    g_playing = false;
    UpdatePlayButton();
    SendMessageW(g_hSeek, TBM_SETPOS, TRUE, 0);
    SetTimeText(0.0f, g_duration);
}

void Advance(bool autoAdvance)
{
    int count = static_cast<int>(g_playlist.size());
    if (count == 0)
        return;

    if (g_current < 0)
    {
        LoadTrack(0, true);
        return;
    }

    if (autoAdvance && g_repeat)
    {
        LoadTrack((g_current + 1) % count, true);
        return;
    }

    int next = 0;

    if (g_shuffle && count > 1)
    {
        do
        {
            next = std::rand() % count;
        } while (next == g_current);
    }
    else
    {
        next = g_current + 1;
    }

    if (next >= count)
    {
        if (autoAdvance)
        {
            g_playing = false;
            UpdatePlayButton();
            SetStatus(L"Playback finished");
            return;
        }

        next = 0;
    }

    LoadTrack(next, true);
}

void PreviousTrack()
{
    int count = static_cast<int>(g_playlist.size());
    if (count == 0)
        return;

    int prev = (g_current <= 0) ? count - 1 : g_current - 1;
    LoadTrack(prev, true);
}

void SeekToTrackbar()
{
    if (!g_soundReady || g_duration <= 0.0f)
        return;

    int pos = static_cast<int>(SendMessageW(g_hSeek, TBM_GETPOS, 0, 0));
    float seconds = g_duration * static_cast<float>(pos) / 1000.0f;
    ma_sound_seek_to_second(&g_sound, seconds);
}

// ---------------------------------------------------------------------------
// Playlist / file dialogs
// ---------------------------------------------------------------------------
int AddToPlaylist(const std::wstring& path)
{
    g_playlist.push_back(path);

    std::wstring name =
        std::filesystem::path(path).filename().wstring();
    if (name.empty())
        name = path;

    LRESULT index = SendMessageW(g_hPlaylist, LB_ADDSTRING, 0,
                                 reinterpret_cast<LPARAM>(name.c_str()));
    return static_cast<int>(index);
}

std::vector<std::wstring> ShowOpenDialog(HWND owner)
{
    std::vector<std::wstring> files;
    std::vector<wchar_t> buffer(64 * 1024, L'\0');

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter =
        L"MP3 Files\0*.mp3\0"
        L"Audio Files\0*.mp3;*.wav;*.flac;*.ogg\0"
        L"All Files\0*.*\0";
    ofn.lpstrFile = buffer.data();
    ofn.nMaxFile = static_cast<DWORD>(buffer.size());
    ofn.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER |
                OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;

    if (!GetOpenFileNameW(&ofn))
        return files;

    wchar_t* p = buffer.data();
    std::wstring first = p;
    p += first.size() + 1;

    // Single selected file.
    if (*p == L'\0')
    {
        if (IsAudioFile(first))
            files.push_back(first);
        return files;
    }

    // Multiple selected files: first is directory, then file names.
    while (*p)
    {
        std::wstring name = p;
        p += name.size() + 1;

        std::filesystem::path full =
            std::filesystem::path(first) / name;

        if (IsAudioFile(full.wstring()))
            files.push_back(full.wstring());
    }

    return files;
}

void OpenFiles(HWND hwnd)
{
    auto files = ShowOpenDialog(hwnd);
    if (files.empty())
        return;

    int firstAdded = static_cast<int>(g_playlist.size());

    for (const auto& file : files)
        AddToPlaylist(file);

    if (g_current < 0 && firstAdded < static_cast<int>(g_playlist.size()))
        LoadTrack(firstAdded, false);

    SetStatus(L"Added " + std::to_wstring(files.size()) + L" file(s)");
}

void HandleDrop(HDROP drop)
{
    UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    int firstAdded = static_cast<int>(g_playlist.size());

    for (UINT i = 0; i < count; ++i)
    {
        UINT len = DragQueryFileW(drop, i, nullptr, 0);
        if (len == 0)
            continue;

        std::wstring path(len + 1, L'\0');
        DragQueryFileW(drop, i, path.data(), len + 1);
        path.resize(len);

        if (IsAudioFile(path))
            AddToPlaylist(path);
    }

    DragFinish(drop);

    if (g_current < 0 && firstAdded < static_cast<int>(g_playlist.size()))
        LoadTrack(firstAdded, false);
}

// ---------------------------------------------------------------------------
// YouTube: yt-dlp + ffmpeg
// ---------------------------------------------------------------------------
std::wstring FindTool(const std::wstring& exeName)
{
    std::wstring local = g_appDir + L"\\tools\\" + exeName;
    if (std::filesystem::exists(local))
        return local;

    wchar_t found[MAX_PATH]{};
    if (SearchPathW(nullptr, exeName.c_str(), nullptr,
                    MAX_PATH, found, nullptr))
    {
        return found;
    }

    return {};
}

struct ProcessResult
{
    bool ok = false;
    DWORD exitCode = 0;
    std::string output;
};

ProcessResult RunProcessCapture(const std::wstring& commandLine)
{
    ProcessResult result;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hRead = nullptr;
    HANDLE hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0))
        return result;

    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    HANDLE hNul = CreateFileW(
        L"NUL",
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &sa,
        OPEN_EXISTING,
        0,
        nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    si.hStdInput = hNul;

    PROCESS_INFORMATION pi{};

    std::vector<wchar_t> mutableCmd(commandLine.begin(), commandLine.end());
    mutableCmd.push_back(L'\0');

    BOOL created = CreateProcessW(
        nullptr,
        mutableCmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);

    CloseHandle(hWrite);
    if (hNul)
        CloseHandle(hNul);

    if (!created)
    {
        CloseHandle(hRead);
        return result;
    }

    std::string output;
    char buffer[4096];
    DWORD bytesRead = 0;

    while (ReadFile(hRead, buffer, sizeof(buffer) - 1,
                    &bytesRead, nullptr) && bytesRead > 0)
    {
        output.append(buffer, bytesRead);
    }

    WaitForSingleObject(pi.hProcess, INFINITE);

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(hRead);

    result.ok = (exitCode == 0);
    result.exitCode = exitCode;
    result.output = std::move(output);

    return result;
}

std::wstring FindMp3PathInLog(const std::string& utf8Log)
{
    std::wstring wideLog = Utf8ToWide(utf8Log);
    std::wstringstream ss(wideLog);
    std::wstring line;
    std::wstring best;

    while (std::getline(ss, line))
    {
        Trim(line);
        if (line.empty())
            continue;

        std::error_code ec;
        if (std::filesystem::exists(line, ec) && !ec &&
            std::filesystem::is_regular_file(line, ec))
        {
            std::wstring ext =
                std::filesystem::path(line).extension().wstring();

            if (_wcsicmp(ext.c_str(), L".mp3") == 0)
                best = line;
        }
    }

    return best;
}

std::wstring FindNewestMp3(const std::wstring& dir)
{
    std::error_code ec;
    std::filesystem::path best;
    auto bestTime = std::filesystem::file_time_type::min();

    for (const auto& entry :
         std::filesystem::directory_iterator(dir, ec))
    {
        if (ec)
            break;

        std::error_code fileEc;
        if (!entry.is_regular_file(fileEc) || fileEc)
            continue;

        std::wstring ext = entry.path().extension().wstring();
        if (_wcsicmp(ext.c_str(), L".mp3") != 0)
            continue;

        auto writeTime = entry.last_write_time(fileEc);
        if (fileEc)
            continue;

        if (best.empty() || writeTime > bestTime)
        {
            best = entry.path();
            bestTime = writeTime;
        }
    }

    return best.wstring();
}

DownloadResult DownloadYouTube(const std::wstring& url)
{
    DownloadResult result;

    std::wstring ytDlp = FindTool(L"yt-dlp.exe");
    std::wstring ffmpeg = FindTool(L"ffmpeg.exe");

    if (ytDlp.empty())
    {
        result.message =
            L"yt-dlp.exe was not found.\n\n"
            L"Place yt-dlp.exe in the tools folder next to the app, "
            L"or add it to PATH.";
        return result;
    }

    if (ffmpeg.empty())
    {
        result.message =
            L"ffmpeg.exe was not found.\n\n"
            L"Place ffmpeg.exe in the tools folder next to the app, "
            L"or add it to PATH. The ffmpeg build must include libmp3lame.";
        return result;
    }

    std::filesystem::path outDir =
        std::filesystem::path(g_musicDir) / L"MiniMp3Player";

    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    if (ec)
    {
        result.message =
            L"Cannot create download directory:\n" + outDir.wstring();
        return result;
    }

    std::wstring outputTemplate =
        (outDir / L"%(title)s.%(ext)s").wstring();

    std::wstring command =
        Quote(ytDlp) +
        L" --no-playlist"
        L" --newline"
        L" --encoding utf-8"
        L" --windows-filenames"
        L" --no-warnings"
        L" -x"
        L" --audio-format mp3"
        L" --audio-quality 0"
        L" --embed-metadata"
        L" --ffmpeg-location " +
        Quote(ffmpeg) +
        L" -o " + Quote(outputTemplate) +
        L" --print after_move:filepath " +
        Quote(url);

    ProcessResult process = RunProcessCapture(command);
    result.log = Utf8ToWide(process.output);

    if (!process.ok)
    {
        result.message =
            L"yt-dlp failed with exit code " +
            std::to_wstring(process.exitCode) +
            L".\n\n" +
            Truncate(result.log, 2000);
        return result;
    }

    result.path = FindMp3PathInLog(process.output);

    if (result.path.empty())
        result.path = FindNewestMp3(outDir.wstring());

    if (result.path.empty())
    {
        result.message =
            L"yt-dlp completed, but no MP3 file was found.\n\n" +
            Truncate(result.log, 2000);
        return result;
    }

    result.ok = true;
    return result;
}

void StartDownload(HWND hwnd)
{
    if (g_downloading.exchange(true))
        return;

    std::wstring url = GetText(g_hUrl);
    Trim(url);

    bool valid =
        !url.empty() &&
        (url.rfind(L"http://", 0) == 0 ||
         url.rfind(L"https://", 0) == 0) &&
        url.find_first_of(L"\"\r\n\t") == std::wstring::npos;

    if (!valid)
    {
        g_downloading = false;
        MessageBoxW(hwnd,
                    L"Paste a valid http:// or https:// YouTube URL.",
                    L"Invalid URL",
                    MB_ICONWARNING);
        return;
    }

    EnableWindow(g_hUrl, FALSE);
    EnableWindow(g_hDownload, FALSE);
    SetStatus(L"Downloading and converting to MP3...");

    std::thread([hwnd, url]()
    {
        auto* result = new DownloadResult(DownloadYouTube(url));

        if (!PostMessageW(hwnd, WM_APP_DOWNLOAD_DONE, 0,
                          reinterpret_cast<LPARAM>(result)))
        {
            delete result;
        }
    }).detach();
}

// ---------------------------------------------------------------------------
// UI creation and layout
// ---------------------------------------------------------------------------
HMENU CreateAppMenu()
{
    HMENU menu = CreateMenu();

    HMENU fileMenu = CreatePopupMenu();
    AppendMenuW(fileMenu, MF_STRING, IDM_OPEN, L"&Open...");
    AppendMenuW(fileMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(fileMenu, MF_STRING, IDM_EXIT, L"E&xit");
    AppendMenuW(menu, MF_POPUP,
                reinterpret_cast<UINT_PTR>(fileMenu), L"&File");

    HMENU playMenu = CreatePopupMenu();
    AppendMenuW(playMenu, MF_STRING, IDM_PLAY, L"&Play / Pause");
    AppendMenuW(playMenu, MF_STRING, IDM_STOP, L"&Stop");
    AppendMenuW(playMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(playMenu, MF_STRING, IDM_PREV, L"P&revious");
    AppendMenuW(playMenu, MF_STRING, IDM_NEXT, L"&Next");
    AppendMenuW(playMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(playMenu, MF_STRING, IDM_REPEAT, L"Repeat &All");
    AppendMenuW(playMenu, MF_STRING, IDM_SHUFFLE, L"S&huffle");
    AppendMenuW(menu, MF_POPUP,
                reinterpret_cast<UINT_PTR>(playMenu), L"&Playback");

    return menu;
}

void CreateControls(HWND hwnd)
{
    g_font = CreateFontW(
        -16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    auto createButton = [&](const wchar_t* text, int id) -> HWND
    {
        return CreateWindowExW(
            0, L"BUTTON", text,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, 0, 0, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            g_hInst, nullptr);
    };

    g_hOpen = createButton(L"Open", IDC_OPEN);
    g_hPlay = createButton(L"Play", IDC_PLAY);
    g_hStop = createButton(L"Stop", IDC_STOP);
    g_hPrev = createButton(L"Prev", IDC_PREV);
    g_hNext = createButton(L"Next", IDC_NEXT);

    g_hVolLabel = CreateWindowW(
        L"STATIC", L"Vol",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        0, 0, 0, 0, hwnd, nullptr, g_hInst, nullptr);

    g_hVolume = CreateWindowExW(
        0, TRACKBAR_CLASSW, L"",
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        0, 0, 0, 0, hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_VOLUME)),
        g_hInst, nullptr);

    g_hTime = CreateWindowW(
        L"STATIC", L"00:00 / 00:00",
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE,
        0, 0, 0, 0, hwnd, nullptr, g_hInst, nullptr);

    g_hSeek = CreateWindowExW(
        0, TRACKBAR_CLASSW, L"",
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        0, 0, 0, 0, hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_SEEK)),
        g_hInst, nullptr);

    g_hPlaylist = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"LISTBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY |
            LBS_NOINTEGRALHEIGHT,
        0, 0, 0, 0, hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PLAYLIST)),
        g_hInst, nullptr);

    g_hUrlLabel = CreateWindowW(
        L"STATIC", L"YouTube URL:",
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE,
        0, 0, 0, 0, hwnd, nullptr, g_hInst, nullptr);

    g_hUrl = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        0, 0, 0, 0, hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_URL)),
        g_hInst, nullptr);

    SendMessageW(g_hUrl, EM_SETCUEBANNER, TRUE,
                 reinterpret_cast<LPARAM>(L"Paste YouTube video URL here..."));

    g_hDownload = createButton(L"Download MP3", IDC_DOWNLOAD);

    g_hStatus = CreateWindowW(
        L"STATIC", L"Ready",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        0, 0, 0, 0, hwnd, nullptr, g_hInst, nullptr);

    EnumChildWindows(
        hwnd,
        [](HWND child, LPARAM lp) -> BOOL
        {
            SendMessageW(child, WM_SETFONT,
                         static_cast<WPARAM>(lp), TRUE);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(g_font));

    SendMessageW(g_hSeek, TBM_SETRANGE, TRUE, MAKELPARAM(0, 1000));
    SendMessageW(g_hSeek, TBM_SETPAGESIZE, 0, 50);

    SendMessageW(g_hVolume, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(g_hVolume, TBM_SETPAGESIZE, 0, 10);
    SendMessageW(g_hVolume, TBM_SETPOS, TRUE,
                 static_cast<LPARAM>(g_volume * 100.0f));

    DragAcceptFiles(hwnd, TRUE);
    SetTimer(hwnd, TIMER_UI, 200, nullptr);
}

void LayoutControls(HWND hwnd)
{
    RECT rc{};
    GetClientRect(hwnd, &rc);

    const int pad = 10;
    const int top = 10;
    const int buttonHeight = 30;
    const int gap = 8;

    int x = pad;

    auto placeButton = [&](HWND button, int width)
    {
        MoveWindow(button, x, top, width, buttonHeight, TRUE);
        x += width + gap;
    };

    placeButton(g_hOpen, 70);
    placeButton(g_hPlay, 90);
    placeButton(g_hStop, 70);
    placeButton(g_hPrev, 70);
    placeButton(g_hNext, 70);

    MoveWindow(g_hVolLabel, x, top + 4, 40, 22, TRUE);
    x += 44;
    MoveWindow(g_hVolume, x, top, 140, buttonHeight, TRUE);

    int seekY = top + buttonHeight + 10;

    MoveWindow(g_hTime, pad, seekY, 120, buttonHeight, TRUE);
    MoveWindow(g_hSeek,
               pad + 126, seekY,
               rc.right - (pad + 126) - pad,
               buttonHeight, TRUE);

    int listY = seekY + buttonHeight + 8;
    int bottomAreaHeight = 76;
    int listHeight = rc.bottom - listY - bottomAreaHeight - pad;

    if (listHeight < 80)
        listHeight = 80;

    MoveWindow(g_hPlaylist,
               pad, listY,
               rc.right - pad * 2,
               listHeight, TRUE);

    int bottomY = rc.bottom - bottomAreaHeight + 4;

    MoveWindow(g_hUrlLabel, pad, bottomY + 4, 94, 20, TRUE);

    const int downloadWidth = 120;
    int editX = pad + 96;
    int editWidth = rc.right - pad * 2 - 96 - downloadWidth - gap;

    MoveWindow(g_hUrl, editX, bottomY, editWidth, 26, TRUE);
    MoveWindow(g_hDownload,
               rc.right - pad - downloadWidth,
               bottomY, downloadWidth, 26, TRUE);

    MoveWindow(g_hStatus,
               pad, bottomY + 32,
               rc.right - pad * 2, 20, TRUE);
}

// ---------------------------------------------------------------------------
// Window procedure
// ---------------------------------------------------------------------------
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg,
                         WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_CREATE:
    {
        SetMenu(hwnd, CreateAppMenu());
        CreateControls(hwnd);
        LayoutControls(hwnd);
        return 0;
    }

    case WM_SIZE:
        LayoutControls(hwnd);
        return 0;

    case WM_GETMINMAXINFO:
    {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        mmi->ptMinTrackSize.x = 760;
        mmi->ptMinTrackSize.y = 500;
        return 0;
    }

    case WM_TIMER:
    {
        if (wParam != TIMER_UI || !g_soundReady)
            return 0;

        float cursor = 0.0f;
        ma_sound_get_cursor_in_seconds(&g_sound, &cursor);

        if (cursor < 0.0f)
            cursor = 0.0f;

        if (!g_seeking && g_duration > 0.0f)
        {
            int pos = static_cast<int>(
                cursor / g_duration * 1000.0f);
            SendMessageW(g_hSeek, TBM_SETPOS, TRUE, pos);
        }

        SetTimeText(cursor, g_duration);

        if (g_playing && ma_sound_at_end(&g_sound))
            Advance(true);

        return 0;
    }

    case WM_HSCROLL:
    {
        HWND control = reinterpret_cast<HWND>(lParam);

        if (control == g_hSeek)
        {
            switch (LOWORD(wParam))
            {
            case TB_THUMBTRACK:
                g_seeking = true;
                break;

            case TB_THUMBPOSITION:
            case TB_ENDTRACK:
            case TB_LINEUP:
            case TB_LINEDOWN:
            case TB_PAGEUP:
            case TB_PAGEDOWN:
            case TB_TOP:
            case TB_BOTTOM:
                g_seeking = false;
                SeekToTrackbar();
                break;
            }
        }
        else if (control == g_hVolume)
        {
            int pos = static_cast<int>(
                SendMessageW(g_hVolume, TBM_GETPOS, 0, 0));

            g_volume = static_cast<float>(pos) / 100.0f;

            if (g_soundReady)
                ma_sound_set_volume(&g_sound, g_volume);
        }

        return 0;
    }

    case WM_COMMAND:
    {
        switch (LOWORD(wParam))
        {
        case IDM_OPEN:
        case IDC_OPEN:
            OpenFiles(hwnd);
            break;

        case IDM_EXIT:
            DestroyWindow(hwnd);
            break;

        case IDM_PLAY:
        case IDC_PLAY:
            TogglePlay();
            break;

        case IDM_STOP:
        case IDC_STOP:
            StopPlayback();
            break;

        case IDM_PREV:
        case IDC_PREV:
            PreviousTrack();
            break;

        case IDM_NEXT:
        case IDC_NEXT:
            Advance(false);
            break;

        case IDM_REPEAT:
            g_repeat = !g_repeat;
            CheckMenuItem(GetMenu(hwnd), IDM_REPEAT,
                          MF_BYCOMMAND |
                          (g_repeat ? MF_CHECKED : MF_UNCHECKED));
            break;

        case IDM_SHUFFLE:
            g_shuffle = !g_shuffle;
            CheckMenuItem(GetMenu(hwnd), IDM_SHUFFLE,
                          MF_BYCOMMAND |
                          (g_shuffle ? MF_CHECKED : MF_UNCHECKED));
            break;

        case IDC_DOWNLOAD:
            StartDownload(hwnd);
            break;

        case IDC_PLAYLIST:
            if (HIWORD(wParam) == LBN_DBLCLK)
            {
                int sel = static_cast<int>(
                    SendMessageW(g_hPlaylist, LB_GETCURSEL, 0, 0));

                if (sel != LB_ERR)
                    LoadTrack(sel, true);
            }
            break;

        default:
            break;
        }

        return 0;
    }

    case WM_DROPFILES:
        HandleDrop(reinterpret_cast<HDROP>(wParam));
        return 0;

    case WM_APP_DOWNLOAD_DONE:
    {
        auto* result = reinterpret_cast<DownloadResult*>(lParam);
        if (!result)
            return 0;

        g_downloading = false;
        EnableWindow(g_hUrl, TRUE);
        EnableWindow(g_hDownload, TRUE);

        if (result->ok)
        {
            int index = AddToPlaylist(result->path);
            LoadTrack(index, true);

            std::wstring name =
                std::filesystem::path(result->path)
                    .filename().wstring();

            SetStatus(L"Downloaded and playing: " + name);
        }
        else
        {
            SetStatus(L"Download failed");
            MessageBoxW(hwnd,
                        result->message.c_str(),
                        L"YouTube Download Failed",
                        MB_ICONERROR);
        }

        delete result;
        return 0;
    }

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, TIMER_UI);
        ShutdownAudio();

        if (g_font)
        {
            DeleteObject(g_font);
            g_font = nullptr;
        }

        PostQuitMessage(0);
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow)
{
    g_hInst = hInstance;
    g_appDir = GetAppDir();
    g_musicDir = GetMusicDir();

    std::srand(static_cast<unsigned>(std::time(nullptr)));

    if (!InitAudio())
    {
        MessageBoxW(nullptr,
                    L"Failed to initialize the audio engine.",
                    L"Mini MP3 Player",
                    MB_ICONERROR);
        return 1;
    }

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = L"MiniMp3PlayerWindow";
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = wc.hIcon;

    if (!RegisterClassExW(&wc))
        return 1;

    HWND hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        L"Mini MP3 Player",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        840, 580,
        nullptr, nullptr, hInstance, nullptr);

    if (!hwnd)
    {
        ShutdownAudio();
        return 1;
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    return static_cast<int>(msg.wParam);
}