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
#include <string>
#include <string_view>
#include <vector>

static NVGcontext* g_vg = nullptr;
static KTUI::Context g_ui;
static JavaVM* g_jvm = nullptr;
static jobject g_activityObj = nullptr;
static jmethodID g_midRequestRender = nullptr;
static jmethodID g_midShowKeyboard = nullptr;
static jmethodID g_midCopyClipboard = nullptr;

static int g_width = 0;
static int g_height = 0;

[[nodiscard]] static std::string IconLabel(std::string_view iconUtf8, std::string_view text) {
    std::string out;
    out.reserve(iconUtf8.size() + 2 + text.size());
    out.append(iconUtf8);
    out.append("  ");
    out.append(text);
    return out;
}

[[nodiscard]] static bool ContainsIgnoreCase(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) return true;
    auto it = std::search(
        haystack.begin(), haystack.end(),
        needle.begin(), needle.end(),
        [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) ==
                   std::tolower(static_cast<unsigned char>(b));
        }
    );
    return it != haystack.end();
}

template<typename Fn>
static void WithJNIEnv(Fn&& fn) {
    if (!g_jvm || !g_activityObj) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (g_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
        if (g_jvm->AttachCurrentThread(&env, nullptr) != JNI_OK) return;
        attached = true;
    }
    fn(env);
    if (attached) g_jvm->DetachCurrentThread();
}

static void OnRequestRedrawJNI() {
    if (!g_midRequestRender) return;
    WithJNIEnv([](JNIEnv* env) { env->CallVoidMethod(g_activityObj, g_midRequestRender); });
}

static void OnShowKeyboardJNI(bool show) {
    if (!g_midShowKeyboard) return;
    WithJNIEnv([show](JNIEnv* env) { env->CallVoidMethod(g_activityObj, g_midShowKeyboard, static_cast<jboolean>(show)); });
}

static void OnCopyClipboardJNI(std::string_view text) {
    if (!g_midCopyClipboard) return;
    std::string str(text);
    WithJNIEnv([&str](JNIEnv* env) {
        jstring jStr = env->NewStringUTF(str.c_str());
        if (jStr) {
            env->CallVoidMethod(g_activityObj, g_midCopyClipboard, jStr);
            env->DeleteLocalRef(jStr);
        }
    });
}

static void RenderAppUI() {
    static std::string searchQuery;
    static std::string lastQuery = "\x01";
    static std::vector<const KTUI_Icons::IconEntry*> filtered;

    // Respeita a barra de status / notch no topo
    if (g_ui.safeAreaTop > 0) {
        int topDp = static_cast<int>(g_ui.safeAreaTop / g_ui.dpiScale);
        if (topDp > 0) g_ui.Spacing(topDp);
    }

    // 1. Barra superior: Tema + Contador
    g_ui.ThemeSwitcherButton(145, 34);
    g_ui.SameLineRight(120);
    g_ui.Badge(std::to_string(filtered.size()) + " icons", g_ui.style.accent);

    g_ui.Spacing(6);

    // 2. Campo de Busca
    g_ui.InputText("search_box", searchQuery, "Buscar ícone (ex: Play, Gamepad, Save)...");

    if (searchQuery != lastQuery) {
        lastQuery = searchQuery;
        filtered.clear();
        filtered.reserve(KTUI_Icons::kAllIcons.size());
        for (const auto& item : KTUI_Icons::kAllIcons) {
            if (ContainsIgnoreCase(item.name, searchQuery)) {
                filtered.push_back(&item);
            }
        }
    }

    g_ui.Spacing(6);

    // Captura a posição Y real onde a caixa começa na tela
    const int gridTopPx = g_ui.GetCursorY();

    // Calcula a altura exata disponível até o fim da tela em dp (evita corte na 1ª linha)
    int availHeightPx = g_height - gridTopPx - g_ui.safeAreaBottom - static_cast<int>(10.0f * g_ui.dpiScale);
    int childHeightDp = std::max(120, static_cast<int>(availHeightPx / g_ui.dpiScale));

    // O ID muda com o tamanho do filtro para resetar o scroll para o topo a cada busca
    std::string childId = "grid_view_" + std::to_string(filtered.size());

    // 3. Grade Virtualizada Rolável com altura explícita
    if (auto child = g_ui.Child(childId, -1, childHeightDp, true)) {
        if (filtered.empty()) {
            g_ui.TextColored(g_ui.style.textDim, "Nenhum ícone encontrado para \"" + searchQuery + "\"");
            return;
        }

        int availW_dp = static_cast<int>(g_ui.GetAvailWidth() / g_ui.dpiScale);
        int cols = (availW_dp >= 560) ? 4 : 2;

        const int btnH_dp = 44;
        const int spacing_dp = g_ui.style.itemSpacingY;
        const int rowStepPx = static_cast<int>(std::round((btnH_dp + spacing_dp) * g_ui.dpiScale));

        int totalItems = static_cast<int>(filtered.size());
        int totalRows = (totalItems + cols - 1) / cols;

        int hiddenTopPx = std::max(0, gridTopPx - g_ui.GetCursorY());
        int firstVisibleRow = std::max(0, (hiddenTopPx / std::max(1, rowStepPx)) - 1);
        int visibleRowsCount = std::max(18, (availHeightPx / std::max(1, rowStepPx)) + 6);
        int lastVisibleRow = std::min(totalRows, firstVisibleRow + visibleRowsCount);

        if (firstVisibleRow > 0) {
            int skipTopDp = static_cast<int>((firstVisibleRow * rowStepPx) / g_ui.dpiScale);
            g_ui.Spacing(skipTopDp);
        }

        std::vector<std::string> rowLabels;
        rowLabels.reserve(static_cast<size_t>(cols));

        for (int row = firstVisibleRow; row < lastVisibleRow; ++row) {
            auto rowScope = g_ui.ID(row);
            rowLabels.clear();

            int startIdx = row * cols;
            int countInRow = std::min(cols, totalItems - startIdx);

            for (int c = 0; c < countInRow; ++c) {
                const auto* icon = filtered[static_cast<size_t>(startIdx + c)];
                rowLabels.push_back(IconLabel(icon->utf8, icon->name));
            }

            // Usa o ButtonRow nativo da KiraThorneUI!
            int clickedCol = g_ui.ButtonRow(rowLabels, btnH_dp);
            if (clickedCol >= 0 && clickedCol < countInRow) {
                const auto* chosen = filtered[static_cast<size_t>(startIdx + clickedCol)];
                std::string code = "KTUI_Icons::";
                code.append(chosen->name);
                OnCopyClipboardJNI(code);
                OnShowKeyboardJNI(false);
                g_ui.Toast("Copiado: " + code, g_ui.style.success);
            }
        }

        int remainingRows = std::max(0, totalRows - lastVisibleRow);
        if (remainingRows > 0) {
            int skipBotDp = static_cast<int>((remainingRows * rowStepPx) / g_ui.dpiScale);
            g_ui.Spacing(skipBotDp);
        }
    }
}

extern "C" {

JNIEXPORT void JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeInit(JNIEnv* env, jobject thiz, jfloat density) {
    env->GetJavaVM(&g_jvm);
    if (g_activityObj) env->DeleteGlobalRef(g_activityObj);
    g_activityObj = env->NewGlobalRef(thiz);

    jclass cls = env->GetObjectClass(thiz);
    g_midRequestRender = env->GetMethodID(cls, "requestRenderFromNative", "()V");
    g_midShowKeyboard  = env->GetMethodID(cls, "setKeyboardVisible", "(Z)V");
    g_midCopyClipboard = env->GetMethodID(cls, "copyToClipboardFromNative", "(Ljava/lang/String;)V");
    env->DeleteLocalRef(cls);

    if (g_vg) {
        nvgDeleteGLES3(g_vg);
        g_vg = nullptr;
    }
    g_vg = nvgCreateGLES3(NVG_ANTIALIAS | NVG_STENCIL_STROKES);
    g_ui.InitGLES3(g_vg, density);
    g_ui.LoadIconFontFromMemory(KTUI::kIconFontTTF.data(), static_cast<int>(KTUI::kIconFontTTF.size()));
    g_ui.ApplyTheme(KTUI::Theme::SilverFang);

    g_ui.onRequestRedraw = OnRequestRedrawJNI;
    g_ui.onShowKeyboard  = OnShowKeyboardJNI;
}

JNIEXPORT void JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeResize(JNIEnv*, jobject, jint w, jint h, jint topInset, jint bottomInset) {
    g_width = w;
    g_height = h;
    g_ui.SetSafeAreaInsets(topInset, bottomInset);
}

JNIEXPORT jint JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeRender(JNIEnv*, jobject) {
    if (g_width <= 0 || g_height <= 0) return 0;
    g_ui.BeginFrame(g_width, g_height);
    RenderAppUI();
    g_ui.EndFrame();
    return static_cast<jint>(g_ui.GetNextFrameDelayMs());
}

JNIEXPORT void JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeTouch(JNIEnv*, jobject, jint action, jint x, jint y) {
    if (action == 0) g_ui.OnTouchDown(x, y);
    else if (action == 1) g_ui.OnTouchUp(x, y);
    else if (action == 2) g_ui.OnTouchMove(x, y);
}

JNIEXPORT void JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeTextCommit(JNIEnv* env, jobject, jstring text) {
    if (!text) return;
    const char* utf = env->GetStringUTFChars(text, nullptr);
    if (utf) {
        g_ui.OnTextCommit(utf);
        env->ReleaseStringUTFChars(text, utf);
    }
}

JNIEXPORT void JNICALL
Java_com_worickb_lucidebrowser_MainActivity_nativeKeySpecial(JNIEnv*, jobject, jint code) {
    if (code == 1) g_ui.OnKeyBackspace();
    else if (code == 2) g_ui.OnKeyEnter();
}

} // extern "C"
