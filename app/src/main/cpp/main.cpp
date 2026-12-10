#include <jni.h>
#include <GLES3/gl3.h>
#include "nanovg.h"
#define NANOVG_GLES3_IMPLEMENTATION
#include "nanovg_gl.h"
#include "KiraThorneUI_Android.h"
#include "KiraThorneUI_Icons.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum class TouchAction : jint {
    Down = 0,
    Up   = 1,
    Move = 2
};

enum class SpecialKey : jint {
    Backspace = 1,
    Enter     = 2
};

struct LayoutMetrics {
    static constexpr int kThemeBtnWidthDp    = 145;
    static constexpr int kThemeBtnHeightDp   = 34;
    static constexpr int kBadgeWidthDp       = 120;
    static constexpr int kSectionSpacingDp   = 6;
    static constexpr float kBottomMarginDp   = 10.0f;
    static constexpr int kMinChildHeightDp   = 120;
    static constexpr int kDesktopBreakpointDp = 560;
    static constexpr int kColsDesktop        = 4;
    static constexpr int kColsMobile         = 2;
    static constexpr int kIconBtnHeightDp    = 44;
    static constexpr int kMinVisibleRows     = 18;
    static constexpr int kRowBuffer          = 6;
};

struct AppState {
    NVGcontext* vg = nullptr;
    KTUI::Context ui{};
    JavaVM* jvm = nullptr;
    jobject activityObj = nullptr;
    jmethodID midRequestRender = nullptr;
    jmethodID midShowKeyboard = nullptr;
    jmethodID midCopyClipboard = nullptr;
    int width = 0;
    int height = 0;
};

AppState g_app{};

[[nodiscard]] float SafeDpiScale() noexcept {
    return (g_app.ui.dpiScale > 0.01f) ? g_app.ui.dpiScale : 1.0f;
}

[[nodiscard]] int PxToDp(float px) noexcept {
    return static_cast<int>(px / SafeDpiScale());
}

struct CaseInsensitiveEqual {
    [[nodiscard]] bool operator()(char a, char b) const noexcept {
        const auto ua = static_cast<unsigned char>(a);
        const auto ub = static_cast<unsigned char>(b);
        return std::tolower(ua) == std::tolower(ub);
    }
};

[[nodiscard]] std::string FormatIconLabel(std::string_view iconUtf8, std::string_view text) {
    std::string out;
    out.reserve(iconUtf8.size() + 2 + text.size());
    out.append(iconUtf8);
    out.append("  ");
    out.append(text);
    return out;
}

[[nodiscard]] bool ContainsIgnoreCase(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) {
        return true;
    }
    const auto it = std::search(
        haystack.begin(), haystack.end(),
        needle.begin(), needle.end(),
        CaseInsensitiveEqual{}
    );
    return it != haystack.end();
}

void ClearPendingJniException(JNIEnv* env) {
    if (env && env->ExceptionCheck()) {
        env->ExceptionClear();
    }
}

template <typename Fn>
void WithJNIEnv(Fn&& fn) {
    if (!g_app.jvm || !g_app.activityObj) {
        return;
    }
    JNIEnv* env = nullptr;
    bool attached = false;
    void* rawEnv = nullptr;

    if (g_app.jvm->GetEnv(&rawEnv, JNI_VERSION_1_6) != JNI_OK) {
        if (g_app.jvm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
            return;
        }
        attached = true;
    } else {
        env = static_cast<JNIEnv*>(rawEnv);
    }

    if (env) {
        fn(env);
        ClearPendingJniException(env);
    }
    if (attached) {
        g_app.jvm->DetachCurrentThread();
    }
}

struct RequestRedrawCall {
    void operator()(JNIEnv* env) const {
        env->CallVoidMethod(g_app.activityObj, g_app.midRequestRender);
    }
};

struct ShowKeyboardCall {
    bool show = false;
    void operator()(JNIEnv* env) const {
        env->CallVoidMethod(
            g_app.activityObj,
            g_app.midShowKeyboard,
            static_cast<jboolean>(show)
        );
    }
};

struct CopyClipboardCall {
    const std::string& text;
    void operator()(JNIEnv* env) const {
        jstring jStr = env->NewStringUTF(text.c_str());
        if (jStr) {
            env->CallVoidMethod(g_app.activityObj, g_app.midCopyClipboard, jStr);
            env->DeleteLocalRef(jStr);
        }
    }
};

void OnRequestRedrawJNI() {
    if (g_app.midRequestRender) {
        WithJNIEnv(RequestRedrawCall{});
    }
}

void OnShowKeyboardJNI(bool show) {
    if (g_app.midShowKeyboard) {
        WithJNIEnv(ShowKeyboardCall{show});
    }
}

void OnCopyClipboardJNI(std::string_view text) {
    if (g_app.midCopyClipboard) {
        const std::string owned(text);
        WithJNIEnv(CopyClipboardCall{owned});
    }
}

void ReleaseNativeResources(JNIEnv* env) {
    if (g_app.vg) {
        nvgDeleteGLES3(g_app.vg);
        g_app.vg = nullptr;
    }
    if (env && g_app.activityObj) {
        env->DeleteGlobalRef(g_app.activityObj);
        g_app.activityObj = nullptr;
    }
    g_app.midRequestRender = nullptr;
    g_app.midShowKeyboard = nullptr;
    g_app.midCopyClipboard = nullptr;
}

void UpdateFilteredIcons(
    std::string_view query,
    std::string& lastQuery,
    std::vector<const KTUI_Icons::IconEntry*>& filtered
) {
    if (query == lastQuery) {
        return;
    }
    lastQuery.assign(query.data(), query.size());
    filtered.clear();
    filtered.reserve(KTUI_Icons::kAllIcons.size());

    for (const auto& item : KTUI_Icons::kAllIcons) {
        if (ContainsIgnoreCase(item.name, query)) {
            filtered.push_back(&item);
        }
    }
}

void RenderIconGrid(
    const std::vector<const KTUI_Icons::IconEntry*>& filtered,
    std::string_view searchQuery,
    int gridTopPx,
    int availHeightPx
) {
    if (filtered.empty()) {
        std::string emptyMsg = "Nenhum ícone encontrado para \"";
        emptyMsg.append(searchQuery);
        emptyMsg.push_back('"');
        g_app.ui.TextColored(g_app.ui.style.textDim, emptyMsg);
        return;
    }

    const float scale = SafeDpiScale();
    const int availW_dp = PxToDp(g_app.ui.GetAvailWidth());
    const int cols = (availW_dp >= LayoutMetrics::kDesktopBreakpointDp)
        ? LayoutMetrics::kColsDesktop
        : LayoutMetrics::kColsMobile;

    const int spacing_dp = g_app.ui.style.itemSpacingY;
    const float rowStepFloat = static_cast<float>(LayoutMetrics::kIconBtnHeightDp + spacing_dp) * scale;
    const int rowStepPx = std::max(1, static_cast<int>(std::round(rowStepFloat)));

    const int totalItems = static_cast<int>(filtered.size());
    const int totalRows = (totalItems + cols - 1) / cols;

    const int hiddenTopPx = std::max(0, gridTopPx - g_app.ui.GetCursorY());
    const int firstVisibleRow = std::max(0, (hiddenTopPx / rowStepPx) - 1);
    const int visibleRowsCount = std::max(
        LayoutMetrics::kMinVisibleRows,
        (availHeightPx / rowStepPx) + LayoutMetrics::kRowBuffer
    );
    const int lastVisibleRow = std::min(totalRows, firstVisibleRow + visibleRowsCount);

    if (firstVisibleRow > 0) {
        g_app.ui.Spacing(PxToDp(static_cast<float>(firstVisibleRow * rowStepPx)));
    }

    static std::vector<std::string> rowLabels;
    rowLabels.reserve(static_cast<std::size_t>(cols));

    for (int row = firstVisibleRow; row < lastVisibleRow; ++row) {
        auto rowScope = g_app.ui.ID(row);
        rowLabels.clear();

        const int startIdx = row * cols;
        const int countInRow = std::min(cols, totalItems - startIdx);

        for (int c = 0; c < countInRow; ++c) {
            const auto* icon = filtered.at(static_cast<std::size_t>(startIdx + c));
            rowLabels.push_back(FormatIconLabel(icon->utf8, icon->name));
        }

        const int clickedCol = g_app.ui.ButtonRow(rowLabels, LayoutMetrics::kIconBtnHeightDp);
        if (clickedCol >= 0 && clickedCol < countInRow) {
            const auto* chosen = filtered.at(static_cast<std::size_t>(startIdx + clickedCol));
            std::string code = "KTUI_Icons::";
            code.append(chosen->name);
            OnCopyClipboardJNI(code);
            OnShowKeyboardJNI(false);
            g_app.ui.Toast("Copiado: " + code, g_app.ui.style.success);
        }
    }

    const int remainingRows = std::max(0, totalRows - lastVisibleRow);
    if (remainingRows > 0) {
        g_app.ui.Spacing(PxToDp(static_cast<float>(remainingRows * rowStepPx)));
    }
}

void RenderAppUI() {
    static std::string searchQuery;
    static std::string lastQuery = "\x01";
    static std::vector<const KTUI_Icons::IconEntry*> filtered;

    if (g_app.ui.safeAreaTop > 0) {
        const int topDp = PxToDp(static_cast<float>(g_app.ui.safeAreaTop));
        if (topDp > 0) {
            g_app.ui.Spacing(topDp);
        }
    }

    g_app.ui.ThemeSwitcherButton(LayoutMetrics::kThemeBtnWidthDp, LayoutMetrics::kThemeBtnHeightDp);
    g_app.ui.SameLineRight(LayoutMetrics::kBadgeWidthDp);
    g_app.ui.Badge(std::to_string(filtered.size()) + " icons", g_app.ui.style.accent);
    g_app.ui.Spacing(LayoutMetrics::kSectionSpacingDp);

    g_app.ui.InputText("search_box", searchQuery, "Buscar ícone (ex: Play, Gamepad, Save)...");
    UpdateFilteredIcons(searchQuery, lastQuery, filtered);
    g_app.ui.Spacing(LayoutMetrics::kSectionSpacingDp);

    const int gridTopPx = g_app.ui.GetCursorY();
    const int marginPx = static_cast<int>(LayoutMetrics::kBottomMarginDp * SafeDpiScale());
    const int availHeightPx = g_app.height - gridTopPx - g_app.ui.safeAreaBottom - marginPx;
    const int childHeightDp = std::max(
        LayoutMetrics::kMinChildHeightDp,
        PxToDp(static_cast<float>(availHeightPx))
    );
    const std::string childId = "grid_view_" + std::to_string(filtered.size());

    if (auto child = g_app.ui.Child(childId, -1, childHeightDp, true)) {
        RenderIconGrid(filtered, searchQuery, gridTopPx, availHeightPx);
    }
}

} // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeInit(JNIEnv* env, jobject thiz, jfloat density) {
    if (!env || !thiz) {
        return;
    }
    ReleaseNativeResources(env);

    env->GetJavaVM(&g_app.jvm);
    g_app.activityObj = env->NewGlobalRef(thiz);

    if (jclass cls = env->GetObjectClass(thiz)) {
        g_app.midRequestRender = env->GetMethodID(cls, "requestRenderFromNative", "()V");
        g_app.midShowKeyboard  = env->GetMethodID(cls, "setKeyboardVisible", "(Z)V");
        g_app.midCopyClipboard = env->GetMethodID(cls, "copyToClipboardFromNative", "(Ljava/lang/String;)V");
        env->DeleteLocalRef(cls);
        ClearPendingJniException(env);
    }

    g_app.vg = nvgCreateGLES3(NVG_ANTIALIAS | NVG_STENCIL_STROKES);
    g_app.ui.InitGLES3(g_app.vg, density);
    g_app.ui.LoadIconFontFromMemory(KTUI::kIconFontTTF.data(), static_cast<int>(KTUI::kIconFontTTF.size()));
    g_app.ui.ApplyTheme(KTUI::Theme::SilverFang);

    g_app.ui.onRequestRedraw = OnRequestRedrawJNI;
    g_app.ui.onShowKeyboard  = OnShowKeyboardJNI;
}

JNIEXPORT void JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeDestroy(JNIEnv* env, jobject) {
    ReleaseNativeResources(env);
}

JNIEXPORT void JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeResize(JNIEnv*, jobject, jint w, jint h, jint topInset, jint bottomInset) {
    g_app.width = w;
    g_app.height = h;
    g_app.ui.SetSafeAreaInsets(topInset, bottomInset);
}

JNIEXPORT jint JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeRender(JNIEnv*, jobject) {
    if (g_app.width <= 0 || g_app.height <= 0 || !g_app.vg) {
        return 0;
    }
    g_app.ui.BeginFrame(g_app.width, g_app.height);
    RenderAppUI();
    g_app.ui.EndFrame();
    return static_cast<jint>(g_app.ui.GetNextFrameDelayMs());
}

JNIEXPORT void JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeTouch(JNIEnv*, jobject, jint action, jint x, jint y) {
    switch (static_cast<TouchAction>(action)) {
        case TouchAction::Down: g_app.ui.OnTouchDown(x, y); break;
        case TouchAction::Up:   g_app.ui.OnTouchUp(x, y);   break;
        case TouchAction::Move: g_app.ui.OnTouchMove(x, y); break;
        default: break;
    }
}

JNIEXPORT void JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeTextCommit(JNIEnv* env, jobject, jstring text) {
    if (!env || !text) {
        return;
    }
    if (const char* utf = env->GetStringUTFChars(text, nullptr)) {
        g_app.ui.OnTextCommit(utf);
        env->ReleaseStringUTFChars(text, utf);
    }
}

JNIEXPORT void JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeKeySpecial(JNIEnv*, jobject, jint code) {
    switch (static_cast<SpecialKey>(code)) {
        case SpecialKey::Backspace: g_app.ui.OnKeyBackspace(); break;
        case SpecialKey::Enter:     g_app.ui.OnKeyEnter();     break;
        default: break;
    }
}

} // extern "C"
