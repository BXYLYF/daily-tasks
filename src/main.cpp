// 每日任务 —— 一个很小的 Windows 桌面程序（C++ / Win32）
//
// 阅读顺序建议：从最下面的 wWinMain 看起（程序入口），
// 再看 WndProc（处理鼠标、键盘等消息），最后看 Render（把界面画出来）。
//
// 为什么省内存、不卡：
//   1. 直接用 Windows 自带的绘图功能，不带浏览器内核。
//   2. 没有动画时程序完全"睡着"等消息，几乎不占 CPU；有动画时才按屏幕刷新率重画。
//   3. 先画到内存里的一张图（双缓冲），再一次性贴到窗口上，所以不闪烁。

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#define _WIN32_WINNT 0x0A00
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>
using std::max;
using std::min;
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>
#include <commctrl.h>
#include <dwmapi.h>

// ───────────────────────── 配色 ─────────────────────────
static const COLORREF C_BG      = RGB(0xED, 0xF1, 0xEF);  // 窗口背景
static const COLORREF C_WHITE   = RGB(0xFF, 0xFF, 0xFF);
static const COLORREF C_INK     = RGB(0x1B, 0x24, 0x20);  // 正文
static const COLORREF C_SUB     = RGB(0x62, 0x6E, 0x69);  // 次要文字
static const COLORREF C_DONE    = RGB(0x8A, 0x96, 0x90);  // 已完成的文字
static const COLORREF C_RING    = RGB(0xA6, 0xB3, 0xAC);  // 未勾选的圆圈
static const COLORREF C_TRACK   = RGB(0xD2, 0xDB, 0xD6);  // 进度条底色
static const COLORREF C_ACCENT  = RGB(0x1E, 0x7F, 0x5C);  // 主色（绿）
static const COLORREF C_ACCENT2 = RGB(0x18, 0x6A, 0x4C);  // 主色，鼠标悬停时
static const COLORREF C_DANGER  = RGB(0xC8, 0x45, 0x2F);  // 删除
static const COLORREF C_TOAST   = RGB(0x26, 0x30, 0x2C);  // 底部提示条
static const COLORREF C_UNDO    = RGB(0x8F, 0xE3, 0xBF);

// ───────────────────────── 数据 ─────────────────────────
struct Task {
    std::wstring text;
    bool  done   = false;
    // 下面是界面用的数值。动画的原理：每一帧让"当前值"朝"目标值"靠近一点。
    float y      = 0;      // 当前位置
    float yTo    = 0;      // 目标位置
    float h      = 0;      // 行高（文字长会自动换行，所以每行高度可能不同）
    float hover  = 0;      // 鼠标悬停程度 0~1
    float check  = 0;      // 勾选动画进度 0~1
    float appear = 1;      // 出现动画进度 0~1
};

// 鼠标指着什么东西
enum HitKind { HIT_NONE, HIT_ROW, HIT_DELETE, HIT_ADD, HIT_UNDO, HIT_DATE, HIT_DAY };
struct Hit {
    HitKind kind = HIT_NONE;
    int row = -1;
    bool operator==(const Hit& o) const { return kind == o.kind && row == o.row; }
};

static const int DAYS = 7;               // 最多安排几天（今天 + 后面 6 天）

struct App {
    HWND hwnd = nullptr, edit = nullptr;
    float s = 1;                       // 屏幕缩放倍数（150% 缩放时是 1.5）
    int W = 0, H = 0;                  // 窗口内容区大小（像素）

    // 每个日期一份任务清单。map 就像字典：用日期（如 L"2026-12-10"）查出那天的任务
    std::map<std::wstring, std::vector<Task>> days;
    SYSTEMTIME week[DAYS]{};           // 从今天起的 7 天，week[0] 就是今天
    std::wstring weekKey[DAYS];        // 这 7 天对应的日期文字
    int sel = 0;                       // 正在看第几天（0 = 今天）
    std::wstring filePath, historyPath;

    HDC mem = nullptr;                 // 双缓冲用的"内存画布"
    HBITMAP bmp = nullptr, oldBmp = nullptr;
    HFONT fDate = nullptr, fText = nullptr, fStrike = nullptr, fSmall = nullptr, fDay = nullptr;
    HBRUSH white = nullptr;

    float scroll = 0, scrollTo = 0, contentH = 0;
    bool  stripOpen = false;           // 7 天选择条是否展开
    float stripA = 0;                  // 展开动画进度 0~1
    float selPos = 0;                  // 选中色块的位置（动画用）
    float dateHover = 0;
    RECT  dateRect{};                  // 顶部日期的可点击范围
    Hit hot, pressed;
    POINT mouse{-1, -1};
    bool tracking = false, active = false;

    bool anim = false;                 // 现在是否有动画在播放
    bool animOn = true;                // 系统设置里是否允许动画

    std::wstring toastText;            // 底部提示条
    bool toastOn = false, canUndo = false;
    float toastA = 0;
    Task undoTask;
    std::wstring undoDay;              // 被删的任务属于哪一天
    size_t undoIndex = 0;
};
static App a;

enum { TIMER_DAY = 1, TIMER_TOAST = 2 };

// 正在看的那一天的任务清单
static std::vector<Task>& Tasks() { return a.days[a.weekKey[a.sel]]; }

static int   P(float v) { return (int)std::lround(v * a.s); }   // 设计尺寸 → 实际像素
static void  Kick() { a.anim = true; InvalidateRect(a.hwnd, nullptr, FALSE); }

// ─────────────────────── 界面尺寸 ───────────────────────
static float StripH()     { return 72 * a.s * a.stripA; }       // 选择条展开时，下面的内容整体下移
static float ListTop()    { return 104 * a.s + StripH(); }
static float InputTop()   { return a.H - 64 * a.s; }
static float ListBottom() { return InputTop() - 12 * a.s; }
static float ListH()      { return max(0.f, ListBottom() - ListTop()); }
static int   TextLeft()   { return P(58); }
static int   TextRight()  { return a.W - P(52); }

static RECT DayRect(int i) {
    float x = 20 * a.s, w = (a.W - 40 * a.s) / DAYS;
    int top = (int)(68 * a.s - 12 * a.s * (1 - a.stripA));
    return { (int)(x + w * i + 2 * a.s), top, (int)(x + w * (i + 1) - 2 * a.s), top + P(66) };
}
static RECT InputRect() { return { P(16), (int)InputTop(), a.W - P(16), (int)InputTop() + P(48) }; }
static RECT AddRect()   { RECT r = InputRect(); return { r.right - P(66), r.top + P(6), r.right - P(6), r.bottom - P(6) }; }
static RECT ToastRect() {
    int y = (int)(ListBottom() + 6 * a.s - 46 * a.s * a.toastA);
    return { P(16), y, a.W - P(16), y + P(40) };
}
static RECT UndoRect()  { RECT r = ToastRect(); return { r.right - P(64), r.top, r.right, r.bottom }; }

// ─────────────────────── 读写文件 ───────────────────────
// 存在 %APPDATA%\DailyTasks\tasks.txt，是普通文本，用记事本就能看。每个日期下面是那天的任务：
//   2026-12-10
//   [x] 已完成的任务
//   [ ] 没完成的任务
//
//   2026-12-12
//   [ ] 提前安排的任务
static std::wstring FromUtf8(const std::string& in) {
    int n = MultiByteToWideChar(CP_UTF8, 0, in.data(), (int)in.size(), nullptr, 0);
    std::wstring out(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, in.data(), (int)in.size(), out.data(), n);
    return out;
}
static std::string ToUtf8(const std::wstring& in) {
    int n = WideCharToMultiByte(CP_UTF8, 0, in.data(), (int)in.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, in.data(), (int)in.size(), out.data(), n, nullptr, nullptr);
    return out;
}
static std::wstring Trim(const std::wstring& v) {
    const wchar_t* ws = L" \t\r\n\x3000";
    size_t b = v.find_first_not_of(ws);
    if (b == std::wstring::npos) return L"";
    return v.substr(b, v.find_last_not_of(ws) - b + 1);
}
static std::wstring DateKey(const SYSTEMTIME& t) {
    wchar_t b[32];
    wsprintfW(b, L"%04d-%02d-%02d", t.wYear, t.wMonth, t.wDay);
    return b;
}

// 往后数 n 天是哪天（跨月、跨年由 Windows 帮我们算）
static SYSTEMTIME AddDays(SYSTEMTIME t, int n) {
    t.wHour = 12;
    t.wMinute = t.wSecond = t.wMilliseconds = 0;
    FILETIME f;
    SystemTimeToFileTime(&t, &f);
    ULARGE_INTEGER v;
    v.LowPart = f.dwLowDateTime;
    v.HighPart = f.dwHighDateTime;
    v.QuadPart += n * 864000000000LL;          // 一天有这么多个"100 纳秒"
    f.dwLowDateTime = v.LowPart;
    f.dwHighDateTime = v.HighPart;
    FileTimeToSystemTime(&f, &t);
    return t;
}
// 设定"今天"，并算出后面的 7 天
static void SetToday(const SYSTEMTIME& now) {
    std::wstring looking = a.weekKey[a.sel];   // 记住正在看的日期，过了零点也尽量停在同一天
    a.sel = 0;
    for (int i = 0; i < DAYS; i++) {
        a.week[i] = AddDays(now, i);
        a.weekKey[i] = DateKey(a.week[i]);
        if (a.weekKey[i] == looking) a.sel = i;
    }
}
// 这一行是不是日期，比如 2026-12-10
static bool IsDate(const std::wstring& v) {
    if (v.size() != 10) return false;
    for (int i = 0; i < 10; i++)
        if (i == 4 || i == 7 ? v[i] != L'-' : (v[i] < L'0' || v[i] > L'9')) return false;
    return true;
}
// 把一天的任务变成文字
static std::wstring DayText(const std::wstring& key, const std::vector<Task>& tasks) {
    if (tasks.empty()) return L"";
    std::wstring out = key + L"\r\n";
    for (auto& t : tasks) out += (t.done ? L"[x] " : L"[ ] ") + t.text + L"\r\n";
    return out + L"\r\n";
}

static void ShowToast(const std::wstring& text, bool undo);

// 已经过去的日子不再显示，搬到 history.txt 里留着，不会丢
static void ArchiveOldDays() {
    auto end = a.days.lower_bound(a.weekKey[0]);     // 第一个"不早于今天"的日期
    std::wstring out;
    for (auto it = a.days.begin(); it != end; ++it) out += DayText(it->first, it->second);
    if (!out.empty()) {
        std::string bytes = ToUtf8(out);
        HANDLE f = CreateFileW(a.historyPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return;       // 没存成功就先不删
        DWORD n = 0;
        bool ok = WriteFile(f, bytes.data(), (DWORD)bytes.size(), &n, nullptr) && n == bytes.size();
        CloseHandle(f);
        if (!ok) return;
    }
    a.days.erase(a.days.begin(), end);
}

static void Save() {
    std::wstring out;
    for (auto& [key, tasks] : a.days) out += DayText(key, tasks);
    std::string bytes = ToUtf8(out);

    // 先写临时文件再替换，这样就算中途断电，旧文件也不会坏
    std::wstring tmp = a.filePath + L".tmp";
    bool ok = false;
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD n = 0;
        ok = WriteFile(f, bytes.data(), (DWORD)bytes.size(), &n, nullptr) && n == bytes.size();
        CloseHandle(f);
        ok = ok && MoveFileExW(tmp.c_str(), a.filePath.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    if (!ok) ShowToast(L"保存失败：这个文件夹可能不允许写入", false);
}

// 找到存数据的文件夹：C:\Users\你\AppData\Roaming\DailyTasks
// 不和 exe 放一起，这样软件升级、卸载都不会碰到你的任务。
// 返回 false 表示旧版的任务没能搬过来。
static bool FindDataFolder() {
    wchar_t exe[MAX_PATH], appData[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring exeDir = exe;
    exeDir = exeDir.substr(0, exeDir.find_last_of(L'\\') + 1);
    DWORD n = GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
    std::wstring dir = n && n < MAX_PATH ? std::wstring(appData) + L"\\DailyTasks\\" : exeDir;
    CreateDirectoryW(dir.c_str(), nullptr);
    a.filePath = dir + L"tasks.txt";
    a.historyPath = dir + L"history.txt";

    // 旧版把数据放在 exe 旁边。第一次运行新版时复制过来（原文件留着当备份）
    auto exists = [](const std::wstring& f) { return GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES; };
    std::wstring old = exeDir + L"tasks.txt";
    if (exists(a.filePath) || !exists(old)) return true;
    CopyFileW((exeDir + L"history.txt").c_str(), a.historyPath.c_str(), TRUE);
    return CopyFileW(old.c_str(), a.filePath.c_str(), TRUE);
}

// 返回 false 表示文件存在但读不了（这时绝不能继续，否则会用空列表覆盖掉旧数据）
static bool Load() {
    SYSTEMTIME now;
    GetLocalTime(&now);
    SetToday(now);
    HANDLE f = CreateFileW(a.filePath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) return false;
        for (auto s : { L"点一下这一行，就能完成任务", L"鼠标移过来，点右边的 × 删除", L"点上面的日期，提前安排后面几天" }) {
            Task t; t.text = s; Tasks().push_back(t);
        }
        return true;
    }
    std::string bytes;
    char buf[4096];
    DWORD n = 0;
    BOOL ok;
    while ((ok = ReadFile(f, buf, sizeof buf, &n, nullptr)) && n) bytes.append(buf, n);
    CloseHandle(f);
    if (!ok) return false;
    if (bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) bytes.erase(0, 3);

    std::wstring all = FromUtf8(bytes), day = a.weekKey[0];
    for (size_t i = 0; i < all.size();) {
        size_t e = all.find(L'\n', i);
        if (e == std::wstring::npos) e = all.size();
        std::wstring line = Trim(all.substr(i, e - i));
        i = e + 1;
        if (IsDate(line)) { day = line; continue; }   // 遇到日期：后面的任务都属于这一天
        Task t;
        if (line.compare(0, 3, L"[x]") == 0)      { t.done = true; line = Trim(line.substr(3)); }
        else if (line.compare(0, 3, L"[ ]") == 0) { line = Trim(line.substr(3)); }
        if (line.empty()) continue;
        t.text = line;
        t.check = t.done ? 1.f : 0.f;
        a.days[day].push_back(t);
    }
    ArchiveOldDays();
    return true;
}

// ─────────────────────── 布局 ───────────────────────
// 算出每一行的高度和目标位置。snap=true 表示直接到位，不播动画。
static void Layout(bool snap) {
    if (!a.mem) return;
    HGDIOBJ old = SelectObject(a.mem, a.fText);
    float y = 0;
    for (auto& t : Tasks()) {
        RECT r{ 0, 0, max(1, TextRight() - TextLeft()), 0 };
        DrawTextW(a.mem, t.text.c_str(), (int)t.text.size(), &r,
                  DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
        t.h = r.bottom + 24 * a.s;
        t.yTo = y;
        if (snap) t.y = y;
        y += t.h;
    }
    SelectObject(a.mem, old);
    a.contentH = y;
    a.scrollTo = std::clamp(a.scrollTo, 0.f, max(0.f, a.contentH - ListH()));
    if (snap) a.scroll = a.scrollTo;
}

static Hit HitTest(POINT p) {
    Hit h;
    RECT add = AddRect();
    if (PtInRect(&add, p)) { h.kind = HIT_ADD; return h; }
    if (a.toastOn) {
        RECT t = ToastRect(), u = UndoRect();
        if (a.canUndo && PtInRect(&u, p)) { h.kind = HIT_UNDO; return h; }
        if (PtInRect(&t, p)) return h;
    }
    if (PtInRect(&a.dateRect, p)) { h.kind = HIT_DATE; return h; }
    if (a.stripOpen)
        for (int i = 0; i < DAYS; i++) {
            RECT d = DayRect(i);
            if (PtInRect(&d, p)) { h.kind = HIT_DAY; h.row = i; return h; }
        }
    if (p.y < ListTop() || p.y >= ListBottom() || p.x < P(12) || p.x >= a.W - P(12)) return h;
    float y = p.y - ListTop() + a.scroll;
    auto& tasks = Tasks();
    for (size_t i = 0; i < tasks.size(); i++) {
        auto& t = tasks[i];
        if (y >= t.y && y < t.y + t.h) {
            h.kind = p.x >= TextRight() ? HIT_DELETE : HIT_ROW;
            h.row = (int)i;
            break;
        }
    }
    return h;
}
static bool IsHotRow(size_t i) {
    return (a.hot.kind == HIT_ROW || a.hot.kind == HIT_DELETE) && a.hot.row == (int)i;
}

// ─────────────────────── 操作 ───────────────────────
// 输入框里的灰色提示字，告诉你现在是给哪天加任务
static void UpdateHint() {
    wchar_t b[64];
    if (a.sel == 0) lstrcpyW(b, L"写一个今天要做的任务");
    else wsprintfW(b, L"写一个%d月%d日要做的任务", a.week[a.sel].wMonth, a.week[a.sel].wDay);
    SendMessageW(a.edit, EM_SETCUEBANNER, TRUE, (LPARAM)b);
    InvalidateRect(a.edit, nullptr, TRUE);
}

// 换了一天之后，让新清单淡入
static void ShowDay() {
    a.scrollTo = 0;
    Layout(true);
    for (auto& t : Tasks()) {
        t.y += 10 * a.s;
        t.hover = t.appear = 0;
        t.check = t.done ? 1.f : 0.f;
    }
    UpdateHint();
    Kick();
}
static void SelectDay(int i) {
    if (i == a.sel) return;
    a.sel = i;
    ShowDay();
}

static void ShowToast(const std::wstring& text, bool undo) {
    a.toastText = text;
    a.canUndo = undo;
    a.toastOn = true;
    SetTimer(a.hwnd, TIMER_TOAST, 5000, nullptr);
    Kick();
}

static void AddFromEdit() {
    wchar_t buf[256];
    GetWindowTextW(a.edit, buf, 256);
    std::wstring text = Trim(buf);
    SetFocus(a.edit);
    if (text.empty()) return;
    SetWindowTextW(a.edit, L"");

    Task t;
    t.text = text;
    t.appear = 0;
    auto& tasks = Tasks();
    tasks.push_back(t);
    Layout(false);
    tasks.back().y = tasks.back().yTo + 16 * a.s;          // 从下方滑上来
    a.scrollTo = max(0.f, a.contentH - ListH());           // 滚到最底，看得见新任务
    Save();
    Kick();
}

static void Toggle(int i) {
    auto& t = Tasks()[i];
    t.done = !t.done;
    Save();
    Kick();
}

static void Remove(int i) {
    auto& tasks = Tasks();
    a.undoTask = tasks[i];
    a.undoDay = a.weekKey[a.sel];
    a.undoIndex = i;
    tasks.erase(tasks.begin() + i);
    Layout(false);
    ShowToast(L"已删除：" + a.undoTask.text, true);
    Save();
}

static void Undo() {
    for (int d = 0; d < DAYS; d++)                         // 删完又切到别的日期：先切回去
        if (a.weekKey[d] == a.undoDay) SelectDay(d);
    auto& tasks = Tasks();
    size_t i = min(a.undoIndex, tasks.size());
    a.undoTask.appear = 0;
    a.undoTask.hover = 0;
    tasks.insert(tasks.begin() + i, a.undoTask);
    Layout(false);
    tasks[i].y = tasks[i].yTo;
    a.toastOn = a.canUndo = false;
    Save();
    Kick();
}

// 程序开着过了零点，也要自动换到新的一天
static void CheckNewDay() {
    SYSTEMTIME now;
    GetLocalTime(&now);
    if (DateKey(now) == a.weekKey[0]) return;
    SetToday(now);
    ArchiveOldDays();
    Save();
    ShowDay();
}

// ─────────────────────── 动画 ───────────────────────
// 推进一帧。返回 true 表示还没播完。
static bool Step(float dt) {
    bool moving = false;
    // 每帧靠近目标的比例；窗口最小化时看不见，直接到位
    float k = a.animOn && !IsIconic(a.hwnd) ? 1 - std::exp(-dt * 18) : 1.f;
    auto ease = [&](float& v, float to, float eps) {
        if (v == to) return;
        v += (to - v) * k;
        if (std::fabs(to - v) < eps) v = to;
        moving = true;
    };
    a.hot = HitTest(a.mouse);
    auto& tasks = Tasks();
    for (size_t i = 0; i < tasks.size(); i++) {
        auto& t = tasks[i];
        ease(t.y, t.yTo, 0.3f);
        ease(t.hover, IsHotRow(i) ? 1.f : 0.f, 0.01f);
        ease(t.check, t.done ? 1.f : 0.f, 0.005f);
        ease(t.appear, 1.f, 0.01f);
    }
    ease(a.stripA, a.stripOpen ? 1.f : 0.f, 0.003f);
    ease(a.selPos, (float)a.sel, 0.005f);
    ease(a.dateHover, a.hot.kind == HIT_DATE ? 1.f : 0.f, 0.01f);
    a.scrollTo = min(a.scrollTo, max(0.f, a.contentH - ListH()));   // 选择条收起后，列表区会变高
    ease(a.scroll, a.scrollTo, 0.3f);
    ease(a.toastA, a.toastOn ? 1.f : 0.f, 0.005f);
    return moving;
}

// ─────────────────────── 画图 ───────────────────────
static COLORREF Mix(COLORREF x, COLORREF y, float t) {
    auto m = [t](int p, int q) { return (int)std::lround(p + (q - p) * t); };
    return RGB(m(GetRValue(x), GetRValue(y)), m(GetGValue(x), GetGValue(y)), m(GetBValue(x), GetBValue(y)));
}
static Gdiplus::Color GC(COLORREF c, float alpha = 1) {
    return Gdiplus::Color((BYTE)std::lround(255 * std::clamp(alpha, 0.f, 1.f)), GetRValue(c), GetGValue(c), GetBValue(c));
}
static void RoundPath(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
    float d = min(r * 2, min(w, h));
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}
static void FillRound(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, Gdiplus::Color c) {
    if (w < 0.5f || h < 0.5f) return;
    Gdiplus::GraphicsPath p;
    RoundPath(p, x, y, w, h, r);
    Gdiplus::SolidBrush b(c);
    g.FillPath(&b, &p);
}
static void Text(HFONT f, COLORREF c, RECT r, const std::wstring& s, UINT fmt) {
    SelectObject(a.mem, f);
    SetTextColor(a.mem, c);
    DrawTextW(a.mem, s.c_str(), (int)s.size(), &r, fmt | DT_NOPREFIX);
}

static void DrawRow(Gdiplus::Graphics& g, Task& t, bool hotDelete, bool hot) {
    float top = ListTop() + t.y - a.scroll, s = a.s;
    if (top > ListBottom() || top + t.h < ListTop()) return;   // 看不见的行不画

    if (t.hover > 0)
        FillRound(g, 12 * s, top + s, a.W - 24 * s, t.h - 2 * s, 8 * s, GC(C_WHITE, t.hover));

    // 圆圈和对勾
    float cx = 34 * s, cy = top + 12 * s + 10.5f * s, r = 10 * s;
    Gdiplus::Pen ring(GC(hot && !hotDelete ? C_ACCENT : C_RING, t.appear), 1.6f * s);
    g.DrawEllipse(&ring, cx - r, cy - r, r * 2, r * 2);
    if (t.check > 0) {
        float rr = (r + 0.8f * s) * t.check;
        Gdiplus::SolidBrush fill(GC(C_ACCENT, t.appear));
        g.FillEllipse(&fill, cx - rr, cy - rr, rr * 2, rr * 2);
        float p = std::clamp((t.check - 0.3f) / 0.7f, 0.f, 1.f);   // 对勾一笔一笔画出来
        if (p > 0) {
            Gdiplus::Pen pen(GC(C_WHITE), 2 * s);
            pen.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
            Gdiplus::PointF A(cx - 4.4f * s, cy + 0.3f * s), B(cx - 1.3f * s, cy + 3.5f * s), C(cx + 4.6f * s, cy - 3.2f * s);
            float p1 = min(1.f, p / 0.4f), p2 = max(0.f, (p - 0.4f) / 0.6f);
            g.DrawLine(&pen, A, Gdiplus::PointF(A.X + (B.X - A.X) * p1, A.Y + (B.Y - A.Y) * p1));
            if (p2 > 0) g.DrawLine(&pen, B, Gdiplus::PointF(B.X + (C.X - B.X) * p2, B.Y + (C.Y - B.Y) * p2));
        }
    }

    // 删除按钮（悬停时才出现）
    if (t.hover > 0.02f) {
        float dx = a.W - 32 * s, d = 4.5f * s;
        Gdiplus::Pen pen(GC(hotDelete ? C_DANGER : C_SUB, t.hover), 1.6f * s);
        pen.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
        g.DrawLine(&pen, dx - d, cy - d, dx + d, cy + d);
        g.DrawLine(&pen, dx - d, cy + d, dx + d, cy - d);
    }
    g.Flush();

    COLORREF back = Mix(C_BG, C_WHITE, t.hover);
    COLORREF ink = Mix(back, Mix(C_INK, C_DONE, t.check), t.appear);
    RECT tr{ TextLeft(), (int)std::lround(top + 12 * s), TextRight(), (int)std::lround(top + t.h) };
    Text(t.done ? a.fStrike : a.fText, ink, tr, t.text, DT_WORDBREAK | DT_EDITCONTROL);
}

// 7 天选择条
static void DrawStrip(Gdiplus::Graphics& g) {
    if (a.stripA <= 0) return;
    const float s = a.s;
    int top = P(62), bottom = P(66) + (int)StripH();
    int saved = SaveDC(a.mem);
    IntersectClipRect(a.mem, 0, top, a.W, bottom);
    g.SetClip(Gdiplus::Rect(0, top, a.W, bottom - top));

    RECT d0 = DayRect(0);
    float cw = (float)(d0.right - d0.left), ch = (float)(d0.bottom - d0.top);
    if (a.hot.kind == HIT_DAY && a.hot.row != a.sel) {
        RECT d = DayRect(a.hot.row);
        FillRound(g, (float)d.left, (float)d.top, cw, ch, 9 * s, GC(C_WHITE));
    }
    float px = 20 * s + (a.W - 40 * s) / DAYS * a.selPos + 2 * s;      // 会滑动的选中色块
    FillRound(g, px, (float)d0.top, cw, ch, 9 * s, GC(C_ACCENT));

    static const wchar_t* W2[] = { L"周日", L"周一", L"周二", L"周三", L"周四", L"周五", L"周六" };
    for (int i = 0; i < DAYS; i++) {
        RECT d = DayRect(i);
        float on = std::clamp(1 - std::fabs(a.selPos - i), 0.f, 1.f);  // 色块盖住多少，字就变白多少
        // 小圆点：有任务没做完是绿点，全做完是灰点，没任务就不画
        auto it = a.days.find(a.weekKey[i]);
        if (it != a.days.end() && !it->second.empty()) {
            bool left = false;
            for (auto& t : it->second) left = left || !t.done;
            Gdiplus::SolidBrush b(GC(Mix(left ? C_ACCENT : C_RING, C_WHITE, on)));
            float r = 2.6f * s, cx = (d.left + d.right) / 2.f, cy = d.top + 56 * s;
            g.FillEllipse(&b, cx - r, cy - r, r * 2, r * 2);
        }
        g.Flush();
        const wchar_t* label = i == 0 ? L"今天" : i == 1 ? L"明天" : W2[a.week[i].wDayOfWeek % 7];
        wchar_t num[8];
        wsprintfW(num, L"%d", a.week[i].wDay);
        Text(a.fSmall, Mix(C_SUB, C_WHITE, on), { d.left, d.top + P(6), d.right, d.top + P(25) }, label,
             DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        Text(a.fDay, Mix(C_INK, C_WHITE, on), { d.left, d.top + P(25), d.right, d.top + P(49) }, num,
             DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    }
    g.ResetClip();
    RestoreDC(a.mem, saved);
}

static void Render() {
    if (!a.mem) return;
    const float s = a.s;
    RECT full{ 0, 0, a.W, a.H };
    SetBkMode(a.mem, OPAQUE);
    SetBkColor(a.mem, C_BG);
    ExtTextOutW(a.mem, 0, 0, ETO_OPAQUE, &full, L"", 0, nullptr);   // 最快的填色方法
    SetBkMode(a.mem, TRANSPARENT);

    Gdiplus::Graphics g(a.mem);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);

    // 顶部：日期 + 完成数
    auto& tasks = Tasks();
    int done = 0;
    for (auto& t : tasks) done += t.done;
    int total = (int)tasks.size();
    static const wchar_t* WEEK[] = { L"星期日", L"星期一", L"星期二", L"星期三", L"星期四", L"星期五", L"星期六" };
    const SYSTEMTIME& day = a.week[a.sel];
    const wchar_t* weekday = WEEK[day.wDayOfWeek % 7];
    wchar_t buf[64];
    wsprintfW(buf, L"%d月%d日", day.wMonth, day.wDay);
    SIZE sd, sw1;                                 // 先量文字多宽，才知道后面的东西画在哪
    SelectObject(a.mem, a.fDate);
    GetTextExtentPoint32W(a.mem, buf, lstrlenW(buf), &sd);
    SelectObject(a.mem, a.fSmall);
    GetTextExtentPoint32W(a.mem, weekday, lstrlenW(weekday), &sw1);
    int wx = P(24) + sd.cx + P(10);
    float ax = wx + sw1.cx + 14 * s, ay = 44 * s;  // 小箭头的位置
    a.dateRect = { P(14), P(18), (int)(ax + 14 * s), P(62) };
    FillRound(g, (float)a.dateRect.left, (float)a.dateRect.top, (float)(a.dateRect.right - a.dateRect.left),
              (float)(a.dateRect.bottom - a.dateRect.top), 9 * s, GC(C_WHITE, a.dateHover));
    Gdiplus::Pen arrow(GC(a.hot.kind == HIT_DATE ? C_ACCENT : C_SUB), 1.7f * s);
    arrow.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
    float ad1 = 2.2f * s * (1 - 2 * a.stripA);     // 展开时箭头翻过来朝上
    g.DrawLine(&arrow, ax - 4.2f * s, ay - ad1, ax, ay + ad1);
    g.DrawLine(&arrow, ax, ay + ad1, ax + 4.2f * s, ay - ad1);
    g.Flush();
    Text(a.fDate, C_INK, { P(24), P(18), a.W, P(62) }, buf, DT_SINGLELINE | DT_VCENTER);
    Text(a.fSmall, C_SUB, { wx, P(25), a.W, P(62) }, weekday, DT_SINGLELINE | DT_VCENTER);
    if (total) {
        bool all = done == total;
        if (all) lstrcpyW(buf, a.sel == 0 ? L"今天全部完成" : L"全部完成");
        else wsprintfW(buf, L"完成 %d / %d", done, total);
        RECT rc{ 0, P(25), a.W - P(24), P(62) };
        Text(a.fSmall, all ? C_ACCENT : C_SUB, rc, buf, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
    }
    DrawStrip(g);

    // 分段进度条：一格代表一个任务
    float bx = 24 * s, bw = a.W - 48 * s, by = 76 * s + StripH(), bh = 6 * s;
    int n = max(1, total);
    float gap = bw / n > 10 * s ? 4 * s : (bw / n > 4 * s ? s : 0);
    float sw = (bw - gap * (n - 1)) / n;
    for (int i = 0; i < n; i++) {
        float x = bx + i * (sw + gap);
        FillRound(g, x, by, sw, bh, bh / 2, GC(C_TRACK));
        if (i < total && tasks[i].check > 0)
            FillRound(g, x, by, sw * tasks[i].check, bh, bh / 2, GC(C_ACCENT));
    }

    // 任务列表（限制在中间区域内画，滚动时不会盖住顶部和底部）
    int saved = SaveDC(a.mem);
    int lt = (int)ListTop(), lb = (int)ListBottom();
    IntersectClipRect(a.mem, 0, lt, a.W, lb);
    g.SetClip(Gdiplus::Rect(0, lt, a.W, max(0, lb - lt)));
    for (size_t i = 0; i < tasks.size(); i++) {
        bool hot = IsHotRow(i);
        DrawRow(g, tasks[i], hot && a.hot.kind == HIT_DELETE, hot);
    }
    if (!total) {
        int mid = (lt + lb) / 2;
        Text(a.fText, C_INK, { 0, mid - P(30), a.W, mid - P(4) }, a.sel == 0 ? L"今天还没有任务" : L"这天还没有任务", DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        Text(a.fSmall, C_SUB, { 0, mid, a.W, mid + P(26) }, L"在下面写一条，按回车添加", DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    }
    if (a.contentH > ListH() && ListH() > 0) {     // 细滚动条
        float th = max(24 * s, ListH() * ListH() / a.contentH);
        float ty = ListTop() + (ListH() - th) * (a.scroll / (a.contentH - ListH()));
        FillRound(g, a.W - 7 * s, ty, 3 * s, th, 1.5f * s, GC(C_RING));
    }
    // 底部提示条
    if (a.toastA > 0) {
        RECT t = ToastRect();
        FillRound(g, (float)t.left, (float)t.top, (float)(t.right - t.left), (float)(t.bottom - t.top), 8 * s, GC(C_TOAST));
        g.Flush();
        RECT tt{ t.left + P(14), t.top, t.right - P(a.canUndo ? 68 : 14), t.bottom };
        Text(a.fSmall, C_WHITE, tt, a.toastText, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        if (a.canUndo) Text(a.fSmall, C_UNDO, UndoRect(), L"撤销", DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }
    g.Flush();
    g.ResetClip();
    RestoreDC(a.mem, saved);

    // 输入框和"添加"按钮
    RECT in = InputRect(), ad = AddRect();
    float iw = (float)(in.right - in.left), ih = (float)(in.bottom - in.top);
    FillRound(g, (float)in.left, (float)in.top, iw, ih, 10 * s, GC(a.active ? C_ACCENT : C_TRACK));
    float b = 1.4f * s;
    FillRound(g, in.left + b, in.top + b, iw - 2 * b, ih - 2 * b, 10 * s - b, GC(C_WHITE));
    FillRound(g, (float)ad.left, (float)ad.top, (float)(ad.right - ad.left), (float)(ad.bottom - ad.top), 7 * s,
              GC(a.hot.kind == HIT_ADD ? C_ACCENT2 : C_ACCENT));
    g.Flush();
    Text(a.fSmall, C_WHITE, ad, L"添加", DT_SINGLELINE | DT_CENTER | DT_VCENTER);
}

// ─────────────────────── 窗口 ───────────────────────
static void FreeFonts() {
    for (HFONT* f : { &a.fDate, &a.fText, &a.fStrike, &a.fSmall, &a.fDay })
        if (*f) { DeleteObject(*f); *f = nullptr; }
}
static void MakeFonts() {
    FreeFonts();
    auto mk = [](float px, int weight, BOOL strike) {
        return CreateFontW(-P(px), 0, 0, 0, weight, FALSE, FALSE, strike, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    };
    a.fDate   = mk(26, FW_BOLD, FALSE);
    a.fText   = mk(15, FW_NORMAL, FALSE);
    a.fStrike = mk(15, FW_NORMAL, TRUE);
    a.fSmall  = mk(13, FW_NORMAL, FALSE);
    a.fDay    = mk(17, FW_BOLD, FALSE);
    SendMessageW(a.edit, WM_SETFONT, (WPARAM)a.fText, TRUE);
}
static void FreeCanvas() {
    if (!a.mem) return;
    SelectObject(a.mem, a.oldBmp);
    DeleteObject(a.bmp);
    DeleteDC(a.mem);
    a.mem = nullptr;
}
static void MakeCanvas() {
    FreeCanvas();
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = a.W;
    bi.bmiHeader.biHeight = -a.H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits;
    a.mem = CreateCompatibleDC(nullptr);
    a.bmp = CreateDIBSection(a.mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    a.oldBmp = (HBITMAP)SelectObject(a.mem, a.bmp);
}
static void PlaceEdit() {
    RECT in = InputRect(), ad = AddRect();
    HDC dc = GetDC(a.edit);
    HGDIOBJ old = SelectObject(dc, a.fText);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(a.edit, dc);
    int h = tm.tmHeight, x = in.left + P(14);
    MoveWindow(a.edit, x, (in.top + in.bottom - h) / 2, max(10, (int)ad.left - P(10) - x), h, TRUE);
}

// 输入框：拦截回车键
static LRESULT CALLBACK EditProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN && w == VK_RETURN) { AddFromEdit(); return 0; }
    if (m == WM_KEYDOWN && w == VK_ESCAPE) { a.stripOpen = false; Kick(); return 0; }
    if (m == WM_CHAR && (w == L'\r' || w == 27)) return 0;         // 不要"叮"的提示音
    return DefSubclassProc(h, m, w, l);
}

static void MouseTo(POINT p) {
    a.mouse = p;
    if (!(HitTest(p) == a.hot)) Kick();
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE: {
        a.hwnd = h;
        a.s = GetDpiForWindow(h) / 96.f;
        a.white = CreateSolidBrush(C_WHITE);
        a.edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, h, nullptr,
                                 GetModuleHandleW(nullptr), nullptr);
        SendMessageW(a.edit, EM_LIMITTEXT, 200, 0);
        UpdateHint();
        SetWindowSubclass(a.edit, EditProc, 1, 0);
        MakeFonts();
        SetTimer(h, TIMER_DAY, 30000, nullptr);
        COLORREF cap = C_BG;
        DwmSetWindowAttribute(h, 35 /* DWMWA_CAPTION_COLOR */, &cap, sizeof cap);
        return 0;
    }
    case WM_SIZE:
        if (w == SIZE_MINIMIZED) return 0;
        a.W = max(1, (int)LOWORD(l));
        a.H = max(1, (int)HIWORD(l));
        MakeCanvas();
        PlaceEdit();
        Layout(true);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_DPICHANGED: {
        a.s = HIWORD(w) / 96.f;
        MakeFonts();
        RECT* r = (RECT*)l;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO:
        ((MINMAXINFO*)l)->ptMinTrackSize = { P(350), P(440) };
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        Render();
        BitBlt(dc, 0, 0, a.W, a.H, a.mem, 0, 0, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (!a.tracking) {
            TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, h, 0 };
            a.tracking = TrackMouseEvent(&t);
        }
        MouseTo({ GET_X_LPARAM(l), GET_Y_LPARAM(l) });
        return 0;
    case WM_MOUSELEAVE:
        a.tracking = false;
        MouseTo({ -1, -1 });
        return 0;
    case WM_LBUTTONDOWN:
        a.pressed = HitTest({ GET_X_LPARAM(l), GET_Y_LPARAM(l) });
        SetCapture(h);
        SetFocus(a.edit);
        return 0;
    case WM_LBUTTONUP: {
        if (GetCapture() != h) return 0;
        ReleaseCapture();
        Hit hit = HitTest({ GET_X_LPARAM(l), GET_Y_LPARAM(l) });
        if (!(hit == a.pressed)) return 0;          // 按下和松开不在同一处，当作反悔
        if (hit.kind == HIT_ROW)         Toggle(hit.row);
        else if (hit.kind == HIT_DELETE) Remove(hit.row);
        else if (hit.kind == HIT_ADD)    AddFromEdit();
        else if (hit.kind == HIT_UNDO)   Undo();
        else if (hit.kind == HIT_DATE)   { a.stripOpen = !a.stripOpen; Kick(); }
        else if (hit.kind == HIT_DAY)    SelectDay(hit.row);
        return 0;
    }
    case WM_MOUSEWHEEL:
        a.scrollTo = std::clamp(a.scrollTo - GET_WHEEL_DELTA_WPARAM(w) * 0.8f * a.s, 0.f, max(0.f, a.contentH - ListH()));
        Kick();
        return 0;
    case WM_SETCURSOR:
        if ((HWND)w == h && LOWORD(l) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            SetCursor(LoadCursorW(nullptr, HitTest(p).kind != HIT_NONE ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)w, C_INK);
        SetBkColor((HDC)w, C_WHITE);
        return (LRESULT)a.white;
    case WM_ACTIVATE:
        a.active = LOWORD(w) != WA_INACTIVE;
        CheckNewDay();
        InvalidateRect(h, nullptr, FALSE);
        break;
    case WM_SETFOCUS:
        SetFocus(a.edit);
        return 0;
    case WM_TIMER:
        if (w == TIMER_DAY) CheckNewDay();
        if (w == TIMER_TOAST) { KillTimer(h, TIMER_TOAST); a.toastOn = false; Kick(); }
        return 0;
    case WM_TIMECHANGE:
        CheckNewDay();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ─────────────────────── 程序入口 ───────────────────────
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    // 只允许开一个，避免两个窗口互相覆盖数据
    const wchar_t* CLS = L"DailyTasksWindow";
    CreateMutexW(nullptr, FALSE, L"Local\\DailyTasksSingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(CLS, nullptr)) {
            if (IsIconic(other)) ShowWindow(other, SW_RESTORE);
            SetForegroundWindow(other);
        }
        return 0;
    }

    if (!FindDataFolder() || !Load()) {
        MessageBoxW(nullptr, L"读不了 tasks.txt，可能正被别的程序占用。\n请关掉它再打开本软件。", L"每日任务", MB_ICONWARNING);
        return 1;
    }

    BOOL animOn = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animOn, 0);
    a.animOn = animOn;

    Gdiplus::GdiplusStartupInput gi;
    ULONG_PTR token;
    Gdiplus::GdiplusStartup(&token, &gi, nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), 0);
    wc.lpszClassName = CLS;
    RegisterClassExW(&wc);

    const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    HWND h = CreateWindowExW(0, CLS, L"每日任务", style, CW_USEDEFAULT, CW_USEDEFAULT, 400, 600, nullptr, nullptr, inst, nullptr);

    // 按屏幕缩放设好大小，放到屏幕中间
    RECT r{ 0, 0, P(400), P(600) };
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, GetDpiForWindow(h));
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY), &mi);
    int ww = r.right - r.left;
    int wh = min((int)(r.bottom - r.top), (int)(mi.rcWork.bottom - mi.rcWork.top));
    SetWindowPos(h, nullptr, (mi.rcWork.left + mi.rcWork.right - ww) / 2, (mi.rcWork.top + mi.rcWork.bottom - wh) / 2,
                 ww, wh, SWP_NOZORDER);
    ShowWindow(h, SW_SHOWNORMAL);
    SetFocus(a.edit);
    Save();

    // 消息循环：没动画就睡觉等消息；有动画就跟着屏幕刷新率一帧一帧画
    LARGE_INTEGER freq, last{}, now;
    QueryPerformanceFrequency(&freq);
    bool idle = true, quit = false;
    MSG msg;
    while (!quit) {
        if (!a.anim) {
            idle = true;
            if (GetMessageW(&msg, nullptr, 0, 0) <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            continue;
        }
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { quit = true; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (quit) break;
        QueryPerformanceCounter(&now);
        float dt = idle ? 1 / 60.f : min(0.05f, (float)(now.QuadPart - last.QuadPart) / freq.QuadPart);
        last = now;
        idle = false;
        a.anim = Step(dt);
        RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOCHILDREN);
        if (FAILED(DwmFlush())) Sleep(8);           // 等屏幕刷新下一帧
    }

    FreeCanvas();
    FreeFonts();
    DeleteObject(a.white);
    Gdiplus::GdiplusShutdown(token);
    return 0;
}
