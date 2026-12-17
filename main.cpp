#include "raylib.h"

#if defined(PLATFORM_WEB)
#include <emscripten/emscripten.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

namespace Config {
constexpr int VIRTUAL_WIDTH = 1000;
constexpr int VIRTUAL_HEIGHT = 650;
constexpr int TARGET_FPS = 60;

constexpr int MAX_SLOTS = 3;
constexpr int MAX_TRAY_ITEMS = 6;
constexpr int MAX_ORDER_ITEMS = 5;
constexpr int MAX_STRIKES = 3;
constexpr int ORDERS_PER_CHAOS_LEVEL = 5;

constexpr float TWO_PI = 6.28318530718f;
constexpr int AUDIO_SAMPLE_RATE = 44100;
constexpr int AUDIO_BUFFER_SIZE = 4096;
constexpr float BGM_DEFAULT_VOLUME = 0.35f;
} // namespace Config

namespace Palette {
constexpr Color BG_INDIGO      = { 15, 16, 36, 255 };
constexpr Color BG_INDIGO_TOP  = { 22, 24, 52, 255 };
constexpr Color PANEL_SLATE    = { 28, 32, 60, 255 };
constexpr Color PANEL_DARK     = { 20, 23, 44, 255 };
constexpr Color PANEL_HOVER    = { 40, 46, 84, 255 };
constexpr Color BORDER_AMBER   = { 245, 166, 35, 255 };
constexpr Color BORDER_DIM     = { 66, 74, 118, 255 };

constexpr Color ACCENT_CYAN    = { 0, 224, 255, 255 };
constexpr Color ACCENT_GREEN   = { 52, 218, 130, 255 };
constexpr Color ACCENT_RED     = { 255, 76, 98, 255 };
constexpr Color ACCENT_PURPLE  = { 188, 108, 255, 255 };
constexpr Color ACCENT_ORANGE  = { 255, 140, 60, 255 };
constexpr Color ACCENT_GOLD    = { 255, 214, 70, 255 };

constexpr Color TEXT_PRIMARY   = { 242, 244, 255, 255 };
constexpr Color TEXT_MUTED     = { 156, 165, 204, 255 };
constexpr Color TEXT_DARK      = { 16, 18, 34, 255 };
} // namespace Palette

enum class IngredientId {
    SKEWER = 0,
    NOODLES,
    BUN,
    MILK_TEA,
    CHILI,
    PICKLE,
    GHOST,
    GLITTER,
    COUNT
};

constexpr int INGREDIENT_COUNT = static_cast<int>(IngredientId::COUNT);

struct IngredientDef {
    IngredientId id;
    const char* name;
    const char* shortCode;
    bool isChaos;
    int basePrice;
    Color color;
    int hotkey;
};

enum class CustomerType {
    NORMAL,
    RUSH,
    STRANGE
};

struct CustomerSlot {
    bool active = false;
    CustomerType type = CustomerType::NORMAL;
    std::string name;
    std::string quote;
    std::vector<IngredientId> order;
    float patience = 0.0f;
    float maxPatience = 1.0f;
    float spawnCooldown = 0.0f;
    float appearAnim = 0.0f;
};

enum class GameState {
    TITLE,
    PLAYING,
    GAME_OVER
};

struct ToastMessage {
    std::string text;
    Color color = Palette::ACCENT_CYAN;
    float timer = 0.0f;
    float maxTime = 2.0f;
};

struct ViewportTransform {
    float scale = 1.0f;
    float offsetX = 0.0f;
    float offsetY = 0.0f;
    float destW = static_cast<float>(Config::VIRTUAL_WIDTH);
    float destH = static_cast<float>(Config::VIRTUAL_HEIGHT);
};

struct ChiptuneSynth {
    float leadPhase = 0.0f;
    float bassPhase = 0.0f;
    float lfoPhase = 0.0f;
    int stepIndex = 0;
    int stepSample = 0;
};

struct GameData {
    GameState state = GameState::TITLE;

    int cash = 0;
    int ordersServed = 0;
    int combo = 0;
    int bestCombo = 0;
    int chaosLevel = 1;
    int starsRemaining = Config::MAX_STRIKES;

    std::array<CustomerSlot, Config::MAX_SLOTS> slots;
    std::vector<IngredientId> tray;

    std::array<float, INGREDIENT_COUNT> buttonFlash{};
    float trayWarnTimer = 0.0f;
    float redFlashTimer = 0.0f;
    float chaosBannerTimer = 0.0f;

    ToastMessage toast;
    std::mt19937 rng{ std::random_device{}() };
};

struct AppContext {
    GameData game;
    RenderTexture2D canvas{};
    AudioStream bgmStream{};
    ChiptuneSynth synth;
    bool bgmLoaded = false;
    bool bgmStarted = false;
    bool bgmMuted = false;
#if !defined(PLATFORM_WEB)
    bool isBorderless = false;
#endif
};

static AppContext gApp;
static short synthBuffer[Config::AUDIO_BUFFER_SIZE];

static const std::array<IngredientDef, INGREDIENT_COUNT> INGREDIENTS = {{
    { IngredientId::SKEWER,   "SKEWER",   "SKW", false,  7, { 245, 148,  66, 255 }, KEY_ONE   },
    { IngredientId::NOODLES,  "NOODLES",  "NDL", false,  6, { 255, 212,  82, 255 }, KEY_TWO   },
    { IngredientId::BUN,      "BUN",      "BUN", false,  5, { 232, 186, 134, 255 }, KEY_THREE },
    { IngredientId::MILK_TEA, "MILK TEA", "TEA", false,  6, { 196, 145, 108, 255 }, KEY_FOUR  },
    { IngredientId::CHILI,    "CHILI",    "CHL", true,   9, { 255,  72,  88, 255 }, KEY_FIVE  },
    { IngredientId::PICKLE,   "PICKLE",   "PKL", true,   8, { 108, 218,  98, 255 }, KEY_SIX   },
    { IngredientId::GHOST,    "GHOST",    "GHO", true,  11, { 112, 232, 255, 255 }, KEY_SEVEN },
    { IngredientId::GLITTER,  "GLITTER",  "GLT", true,  12, { 216, 118, 255, 255 }, KEY_EIGHT }
}};

// -----------------------------------------------------------------------------
// Procedural Night-Market Chiptune BGM (~110 BPM Pentatonic Loop)
// -----------------------------------------------------------------------------

static float ComputeStepEnvelope(int sampleIdx, int totalSamples, int attackSamples, int releaseSamples, float decayAmount) {
    if (totalSamples <= 0) return 0.0f;
    float env = 1.0f;
    if (sampleIdx < attackSamples) {
        env *= static_cast<float>(sampleIdx) / static_cast<float>(attackSamples);
    }
    int releaseStart = totalSamples - releaseSamples;
    if (sampleIdx > releaseStart) {
        float rem = static_cast<float>(totalSamples - sampleIdx) / static_cast<float>(releaseSamples);
        env *= std::max(0.0f, rem);
    }
    float t = static_cast<float>(sampleIdx) / static_cast<float>(totalSamples);
    env *= (1.0f - decayAmount * t);
    return env;
}

static void FillBgmBuffer(short* buffer, int sampleCount) {
    // 110 BPM eighth-note step (~0.2727s per step, 32 steps = 4 bars)
    constexpr int STEPS_IN_LOOP = 32;
    constexpr int SAMPLES_PER_STEP = (Config::AUDIO_SAMPLE_RATE * 60) / (110 * 2);

    // D minor / F major pentatonic notes in Hz (0.0f = rest)
    constexpr float D4 = 293.66f;
    constexpr float F4 = 349.23f;
    constexpr float G4 = 392.00f;
    constexpr float A4 = 440.00f;
    constexpr float C5 = 523.25f;
    constexpr float D5 = 587.33f;
    constexpr float F5 = 698.46f;

    constexpr float D2 = 73.42f;
    constexpr float F2 = 87.31f;
    constexpr float G2 = 98.00f;
    constexpr float A2 = 110.00f;
    constexpr float C3 = 130.81f;

    static constexpr std::array<float, STEPS_IN_LOOP> LEAD_NOTES = {
        A4, C5, D5, A4,  F4, G4, A4, 0.0f,
        G4, A4, C5, D5,  C5, A4, G4, 0.0f,
        F4, A4, C5, F5,  D5, C5, A4, G4,
        A4, G4, F4, D4,  F4, G4, A4, 0.0f
    };

    static constexpr std::array<float, STEPS_IN_LOOP> BASS_NOTES = {
        D2, 0.0f, D2, A2,  D2, 0.0f, A2, 0.0f,
        G2, 0.0f, G2, D2,  G2, 0.0f, D2, 0.0f,
        F2, 0.0f, F2, C3,  F2, 0.0f, C3, 0.0f,
        C3, 0.0f, C3, G2,  A2, 0.0f, A2, 0.0f
    };

    const float invSampleRate = 1.0f / static_cast<float>(Config::AUDIO_SAMPLE_RATE);

    for (int i = 0; i < sampleCount; ++i) {
        float leadFreq = LEAD_NOTES[gApp.synth.stepIndex];
        float bassFreq = BASS_NOTES[gApp.synth.stepIndex];

        float leadSample = 0.0f;
        if (leadFreq > 0.0f) {
            float lfo = std::sin(Config::TWO_PI * gApp.synth.lfoPhase) * 0.0035f;
            gApp.synth.leadPhase += (leadFreq * (1.0f + lfo)) * invSampleRate;
            if (gApp.synth.leadPhase >= 1.0f) gApp.synth.leadPhase -= 1.0f;

            float tri = 1.0f - 4.0f * std::fabs(gApp.synth.leadPhase - 0.5f);
            float pulse = (gApp.synth.leadPhase < 0.35f) ? 0.75f : -0.75f;
            float env = ComputeStepEnvelope(gApp.synth.stepSample, SAMPLES_PER_STEP, 440, 660, 0.45f);
            leadSample = (0.74f * tri + 0.26f * pulse) * env;
        }

        float bassSample = 0.0f;
        if (bassFreq > 0.0f) {
            gApp.synth.bassPhase += bassFreq * invSampleRate;
            if (gApp.synth.bassPhase >= 1.0f) gApp.synth.bassPhase -= 1.0f;

            float sineBass = std::sin(Config::TWO_PI * gApp.synth.bassPhase);
            float triBass = 1.0f - 4.0f * std::fabs(gApp.synth.bassPhase - 0.5f);
            float env = ComputeStepEnvelope(gApp.synth.stepSample, SAMPLES_PER_STEP, 520, 880, 0.35f);
            bassSample = (0.68f * sineBass + 0.32f * triBass) * env;
        }

        gApp.synth.lfoPhase += 4.5f * invSampleRate;
        if (gApp.synth.lfoPhase >= 1.0f) gApp.synth.lfoPhase -= 1.0f;

        float mixed = leadSample * 0.30f + bassSample * 0.38f;
        float pcm = mixed * 32767.0f;
        if (pcm > 32767.0f) pcm = 32767.0f;
        if (pcm < -32767.0f) pcm = -32767.0f;
        buffer[i] = static_cast<short>(pcm);

        gApp.synth.stepSample++;
        if (gApp.synth.stepSample >= SAMPLES_PER_STEP) {
            gApp.synth.stepSample = 0;
            gApp.synth.stepIndex = (gApp.synth.stepIndex + 1) % STEPS_IN_LOOP;
        }
    }
}

// -----------------------------------------------------------------------------
// Window, Viewport, Audio & Input Helpers
// -----------------------------------------------------------------------------

#if !defined(PLATFORM_WEB)
static void CenterWindowOnCurrentMonitor(int width, int height) {
    int monitor = GetCurrentMonitor();
    Vector2 monPos = GetMonitorPosition(monitor);
    int monW = GetMonitorWidth(monitor);
    int monH = GetMonitorHeight(monitor);
    int posX = static_cast<int>(monPos.x) + (monW - width) / 2;
    int posY = static_cast<int>(monPos.y) + (monH - height) / 2;
    SetWindowPosition(posX, posY);
}

static void ApplyBorderlessFullscreen(bool enable, bool& isBorderless) {
#if defined(RAYLIB_VERSION_MAJOR) && (RAYLIB_VERSION_MAJOR >= 5)
    if (enable != isBorderless) {
        ToggleBorderlessWindowed();
        isBorderless = enable;
        if (!isBorderless) {
            SetWindowSize(Config::VIRTUAL_WIDTH, Config::VIRTUAL_HEIGHT);
            CenterWindowOnCurrentMonitor(Config::VIRTUAL_WIDTH, Config::VIRTUAL_HEIGHT);
        }
    }
#else
    int monitor = GetCurrentMonitor();
    Vector2 monPos = GetMonitorPosition(monitor);
    int monW = GetMonitorWidth(monitor);
    int monH = GetMonitorHeight(monitor);
    if (enable) {
        SetWindowState(FLAG_WINDOW_UNDECORATED);
        SetWindowPosition(static_cast<int>(monPos.x), static_cast<int>(monPos.y));
        SetWindowSize(monW, monH);
    } else {
        ClearWindowState(FLAG_WINDOW_UNDECORATED);
        SetWindowSize(Config::VIRTUAL_WIDTH, Config::VIRTUAL_HEIGHT);
        CenterWindowOnCurrentMonitor(Config::VIRTUAL_WIDTH, Config::VIRTUAL_HEIGHT);
    }
    isBorderless = enable;
#endif
}
#endif

static ViewportTransform ComputeViewportTransform() {
    int winW = GetScreenWidth();
    int winH = GetScreenHeight();
    if (winW <= 0) winW = 1;
    if (winH <= 0) winH = 1;

    float scaleX = static_cast<float>(winW) / static_cast<float>(Config::VIRTUAL_WIDTH);
    float scaleY = static_cast<float>(winH) / static_cast<float>(Config::VIRTUAL_HEIGHT);
    float scale = std::min(scaleX, scaleY);
    if (scale <= 0.0f) {
        scale = 0.001f;
    }

    ViewportTransform vt;
    vt.scale = scale;
    vt.destW = static_cast<float>(Config::VIRTUAL_WIDTH) * scale;
    vt.destH = static_cast<float>(Config::VIRTUAL_HEIGHT) * scale;
    vt.offsetX = (static_cast<float>(winW) - vt.destW) * 0.5f;
    vt.offsetY = (static_cast<float>(winH) - vt.destH) * 0.5f;
    return vt;
}

static Vector2 GetVirtualMousePosition(const ViewportTransform& vt) {
    if (vt.scale <= 0.0f) {
        return { -1.0f, -1.0f };
    }
    Vector2 raw = GetMousePosition();
    return {
        (raw.x - vt.offsetX) / vt.scale,
        (raw.y - vt.offsetY) / vt.scale
    };
}

static bool IsButtonHovered(Vector2 mouse, Rectangle rec, bool enabled) {
#if defined(PLATFORM_WEB)
    (void)mouse;
    (void)rec;
    (void)enabled;
    return false;
#else
    return enabled && CheckCollisionPointRec(mouse, rec);
#endif
}

static bool IsButtonPressedDown(Vector2 mouse, Rectangle rec, bool enabled) {
    return enabled && IsMouseButtonDown(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, rec);
}

static void ToggleBgmMute() {
    gApp.bgmMuted = !gApp.bgmMuted;
    if (gApp.bgmLoaded) {
        SetAudioStreamVolume(gApp.bgmStream, gApp.bgmMuted ? 0.0f : Config::BGM_DEFAULT_VOLUME);
    }
}

// -----------------------------------------------------------------------------
// Drawing Helpers (Pure Raylib Primitives + ASCII Text)
// -----------------------------------------------------------------------------

static void DrawTextCentered(const char* text, int centerX, int y, int fontSize, Color color) {
    int width = MeasureText(text, fontSize);
    DrawText(text, centerX - width / 2, y, fontSize, color);
}

static void DrawTextWrapped(const char* text, int x, int y, int maxWidth, int fontSize, int lineSpacing, Color color) {
    std::string input(text);
    std::string currentLine;
    std::string word;
    int drawY = y;

    auto flushWord = [&](const std::string& w) {
        if (w.empty()) return;
        std::string candidate = currentLine.empty() ? w : (currentLine + " " + w);
        if (MeasureText(candidate.c_str(), fontSize) <= maxWidth) {
            currentLine = candidate;
        } else {
            if (!currentLine.empty()) {
                DrawText(currentLine.c_str(), x, drawY, fontSize, color);
                drawY += fontSize + lineSpacing;
            }
            currentLine = w;
        }
    };

    for (char c : input) {
        if (c == ' ' || c == '\n') {
            flushWord(word);
            word.clear();
            if (c == '\n' && !currentLine.empty()) {
                DrawText(currentLine.c_str(), x, drawY, fontSize, color);
                drawY += fontSize + lineSpacing;
                currentLine.clear();
            }
        } else {
            word.push_back(c);
        }
    }
    flushWord(word);
    if (!currentLine.empty()) {
        DrawText(currentLine.c_str(), x, drawY, fontSize, color);
    }
}

static void DrawStar(Vector2 center, float outerRadius, float innerRadius, Color fillColor, Color outlineColor) {
    constexpr int POINTS = 5;
    constexpr float PI_F = Config::TWO_PI * 0.5f;
    Vector2 verts[POINTS * 2];

    for (int i = 0; i < POINTS * 2; ++i) {
        float angle = -PI_F / 2.0f + i * (PI_F / POINTS);
        float r = (i % 2 == 0) ? outerRadius : innerRadius;
        verts[i] = { center.x + std::cos(angle) * r, center.y + std::sin(angle) * r };
    }

    for (int i = 0; i < POINTS * 2; ++i) {
        int next = (i + 1) % (POINTS * 2);
        DrawTriangle(center, verts[next], verts[i], fillColor);
        DrawLineEx(verts[i], verts[next], 1.5f, outlineColor);
    }
}

static void DrawIngredientIcon(IngredientId id, Vector2 center, float scale, Color accent) {
    switch (id) {
        case IngredientId::SKEWER: {
            DrawLineEx({ center.x - 10 * scale, center.y + 8 * scale },
                       { center.x + 10 * scale, center.y - 8 * scale }, 2.5f * scale, Palette::TEXT_PRIMARY);
            DrawCircleV({ center.x - 3 * scale, center.y + 2 * scale }, 4.0f * scale, accent);
            DrawCircleV({ center.x + 3 * scale, center.y - 2 * scale }, 4.0f * scale, Palette::ACCENT_ORANGE);
            break;
        }
        case IngredientId::NOODLES: {
            DrawRectangleRounded({ center.x - 9 * scale, center.y - 1 * scale, 18 * scale, 9 * scale },
                                 0.4f, 6, Palette::PANEL_DARK);
            DrawLineEx({ center.x - 8 * scale, center.y - 4 * scale },
                       { center.x + 8 * scale, center.y - 4 * scale }, 2.0f * scale, accent);
            DrawLineEx({ center.x - 7 * scale, center.y - 8 * scale },
                       { center.x + 7 * scale, center.y - 8 * scale }, 2.0f * scale, accent);
            DrawRectangleLinesEx({ center.x - 9 * scale, center.y - 1 * scale, 18 * scale, 9 * scale },
                                 1.5f, accent);
            break;
        }
        case IngredientId::BUN: {
            DrawCircleV({ center.x, center.y + 2 * scale }, 9.0f * scale, accent);
            DrawRectangle(static_cast<int>(center.x - 10 * scale),
                          static_cast<int>(center.y + 4 * scale),
                          static_cast<int>(20 * scale),
                          static_cast<int>(7 * scale), Palette::PANEL_SLATE);
            DrawLineEx({ center.x - 9 * scale, center.y + 4 * scale },
                       { center.x + 9 * scale, center.y + 4 * scale }, 2.0f * scale, accent);
            break;
        }
        case IngredientId::MILK_TEA: {
            DrawRectangleRounded({ center.x - 6 * scale, center.y - 4 * scale, 12 * scale, 14 * scale },
                                 0.2f, 4, accent);
            DrawLineEx({ center.x + 1 * scale, center.y - 4 * scale },
                       { center.x + 5 * scale, center.y - 11 * scale }, 2.5f * scale, Palette::ACCENT_CYAN);
            DrawCircleV({ center.x - 2 * scale, center.y + 6 * scale }, 1.8f * scale, Palette::TEXT_DARK);
            DrawCircleV({ center.x + 2 * scale, center.y + 6 * scale }, 1.8f * scale, Palette::TEXT_DARK);
            break;
        }
        case IngredientId::CHILI: {
            DrawTriangle({ center.x - 7 * scale, center.y - 4 * scale },
                         { center.x + 3 * scale, center.y + 9 * scale },
                         { center.x + 7 * scale, center.y - 6 * scale }, accent);
            DrawLineEx({ center.x + 3 * scale, center.y - 6 * scale },
                       { center.x + 6 * scale, center.y - 11 * scale }, 2.0f * scale, Palette::ACCENT_GREEN);
            break;
        }
        case IngredientId::PICKLE: {
            DrawRectangleRounded({ center.x - 9 * scale, center.y - 5 * scale, 18 * scale, 10 * scale },
                                 0.9f, 8, accent);
            DrawCircleV({ center.x - 4 * scale, center.y }, 1.5f * scale, Palette::TEXT_DARK);
            DrawCircleV({ center.x + 3 * scale, center.y - 1 * scale }, 1.5f * scale, Palette::TEXT_DARK);
            break;
        }
        case IngredientId::GHOST: {
            DrawCircleV({ center.x, center.y - 2 * scale }, 7.5f * scale, accent);
            DrawRectangle(static_cast<int>(center.x - 7.5f * scale),
                          static_cast<int>(center.y - 2 * scale),
                          static_cast<int>(15 * scale),
                          static_cast<int>(10 * scale), accent);
            DrawCircleV({ center.x - 2.5f * scale, center.y - 2 * scale }, 1.8f * scale, Palette::TEXT_DARK);
            DrawCircleV({ center.x + 2.5f * scale, center.y - 2 * scale }, 1.8f * scale, Palette::TEXT_DARK);
            break;
        }
        case IngredientId::GLITTER: {
            DrawTriangle({ center.x, center.y - 10 * scale },
                         { center.x - 3 * scale, center.y },
                         { center.x + 3 * scale, center.y }, accent);
            DrawTriangle({ center.x, center.y + 10 * scale },
                         { center.x + 3 * scale, center.y },
                         { center.x - 3 * scale, center.y }, accent);
            DrawTriangle({ center.x - 10 * scale, center.y },
                         { center.x, center.y + 3 * scale },
                         { center.x, center.y - 3 * scale }, Palette::ACCENT_GOLD);
            DrawTriangle({ center.x + 10 * scale, center.y },
                         { center.x, center.y - 3 * scale },
                         { center.x, center.y + 3 * scale }, Palette::ACCENT_GOLD);
            break;
        }
        default:
            break;
    }
}

static void DrawNightMarketBackground() {
    ClearBackground(Palette::BG_INDIGO);

    // Soft layered night-sky bands
    DrawRectangle(0, 0, Config::VIRTUAL_WIDTH, 180, Palette::BG_INDIGO_TOP);
    DrawRectangle(0, 180, Config::VIRTUAL_WIDTH, 90, { 19, 20, 44, 255 });

    // Subtle neon grid lines
    for (int x = 0; x < Config::VIRTUAL_WIDTH; x += 50) {
        DrawLine(x, 82, x, Config::VIRTUAL_HEIGHT, { 26, 29, 58, 120 });
    }
    for (int y = 90; y < Config::VIRTUAL_HEIGHT; y += 50) {
        DrawLine(0, y, Config::VIRTUAL_WIDTH, y, { 26, 29, 58, 120 });
    }

    // Hanging night-market lanterns along top edge
    for (int i = 0; i < 9; ++i) {
        int lx = 60 + i * 110;
        Color lanternCol = (i % 2 == 0) ? Color{ 245, 130, 40, 45 } : Color{ 225, 65, 95, 40 };
        DrawCircle(lx, 84, 26, lanternCol);
        DrawCircle(lx, 84, 12, { lanternCol.r, lanternCol.g, lanternCol.b, 95 });
    }
}

// -----------------------------------------------------------------------------
// Gameplay Logic
// -----------------------------------------------------------------------------

static void ShowToast(GameData& game, const std::string& text, Color color, float duration = 2.0f) {
    game.toast.text = text;
    game.toast.color = color;
    game.toast.timer = duration;
    game.toast.maxTime = duration;
}

static std::string PickRandomItem(const std::vector<const char*>& pool, std::mt19937& rng) {
    std::uniform_int_distribution<size_t> dist(0, pool.size() - 1);
    return pool[dist(rng)];
}

static void SpawnCustomer(GameData& game, int slotIdx) {
    CustomerSlot& slot = game.slots[slotIdx];
    slot.active = true;
    slot.order.clear();
    slot.appearAnim = 1.0f;

    // Escalating type probabilities with chaosLevel
    std::uniform_int_distribution<int> rollDist(0, 99);
    int roll = rollDist(game.rng);
    int strangeChance = std::min(42, 16 + (game.chaosLevel - 1) * 6);
    int rushChance = std::min(36, 18 + (game.chaosLevel - 1) * 4);

    if (roll < strangeChance) {
        slot.type = CustomerType::STRANGE;
    } else if (roll < strangeChance + rushChance) {
        slot.type = CustomerType::RUSH;
    } else {
        slot.type = CustomerType::NORMAL;
    }

    static const std::vector<const char*> NORMAL_NAMES = {
        "Night Commuter", "Hungry Student", "Street Photographer",
        "Arcade Regular", "Late Baker", "Scooter Rider"
    };
    static const std::vector<const char*> RUSH_NAMES = {
        "Last-Train Runner", "Delivery Ace", "Overtime Coder",
        "Midnight Courier", "Concert Dasher", "Taxi Driver"
    };
    static const std::vector<const char*> STRANGE_NAMES = {
        "Neon Wizard", "Time Traveler", "Suspicious Cat?",
        "Alley Oracle", "3AM Raccoon", "Sleepy Cyborg", "Disco Phantom"
    };

    static const std::vector<const char*> NORMAL_QUOTES = {
        "Just got off shift, feed me!",
        "Smells amazing from down the block.",
        "Make it hot and keep it simple.",
        "My midnight cravings led me here."
    };
    static const std::vector<const char*> RUSH_QUOTES = {
        "Bus leaves in 30 seconds! Hurry!",
        "No time to chew, wrap it fast!",
        "Double-time! I'll tip for speed!",
        "Boss is waiting on this order!"
    };
    static const std::vector<const char*> STRANGE_QUOTES = {
        "Put something forbidden on top.",
        "My timeline requires this exact meal.",
        "Meow. I mean, normal human food.",
        "Does it glow in the dark? Good."
    };

    if (slot.type == CustomerType::NORMAL) {
        slot.name = PickRandomItem(NORMAL_NAMES, game.rng);
        slot.quote = PickRandomItem(NORMAL_QUOTES, game.rng);
    } else if (slot.type == CustomerType::RUSH) {
        slot.name = PickRandomItem(RUSH_NAMES, game.rng);
        slot.quote = PickRandomItem(RUSH_QUOTES, game.rng);
    } else {
        slot.name = PickRandomItem(STRANGE_NAMES, game.rng);
        slot.quote = PickRandomItem(STRANGE_QUOTES, game.rng);
    }

    // Order length scales with chaosLevel (2 up to 5)
    int minLen = (game.chaosLevel >= 3) ? 3 : 2;
    int maxLen = std::min(Config::MAX_ORDER_ITEMS, 2 + game.chaosLevel);
    std::uniform_int_distribution<int> lenDist(minLen, maxLen);
    int orderLen = lenDist(game.rng);

    int chaosItemChance = std::min(65, 18 + (game.chaosLevel - 1) * 11);
    std::uniform_int_distribution<int> normalPick(0, 3);
    std::uniform_int_distribution<int> chaosPick(4, 7);

    // Guarantee at least 1 wildcard chaos item for STRANGE customers
    int guaranteedChaosPos = -1;
    if (slot.type == CustomerType::STRANGE) {
        std::uniform_int_distribution<int> posDist(0, orderLen - 1);
        guaranteedChaosPos = posDist(game.rng);
    }

    for (int i = 0; i < orderLen; ++i) {
        if (i == guaranteedChaosPos) {
            slot.order.push_back(static_cast<IngredientId>(chaosPick(game.rng)));
        } else {
            bool pickChaos = (rollDist(game.rng) < chaosItemChance);
            int idx = pickChaos ? chaosPick(game.rng) : normalPick(game.rng);
            slot.order.push_back(static_cast<IngredientId>(idx));
        }
    }

    // Patience timer shrinks as chaosLevel increases
    float chaosScale = std::max(0.48f, 1.0f - (game.chaosLevel - 1) * 0.08f);
    float baseTime = (16.5f + orderLen * 2.2f) * chaosScale;

    if (slot.type == CustomerType::RUSH) {
        baseTime *= 0.65f;
    } else if (slot.type == CustomerType::STRANGE) {
        baseTime *= 1.15f;
    }

    slot.maxPatience = std::max(7.5f, baseTime);
    slot.patience = slot.maxPatience;
}

static void ResetGame(GameData& game, GameState targetState) {
    game.state = targetState;
    game.cash = 0;
    game.ordersServed = 0;
    game.combo = 0;
    game.bestCombo = 0;
    game.chaosLevel = 1;
    game.starsRemaining = Config::MAX_STRIKES;

    game.tray.clear();
    game.buttonFlash.fill(0.0f);
    game.trayWarnTimer = 0.0f;
    game.redFlashTimer = 0.0f;
    game.chaosBannerTimer = 0.0f;
    game.toast = {};

    for (int i = 0; i < Config::MAX_SLOTS; ++i) {
        game.slots[i] = CustomerSlot{};
    }

    if (targetState == GameState::PLAYING) {
        SpawnCustomer(game, 0);
        SpawnCustomer(game, 1);
        game.slots[2].spawnCooldown = 1.4f;
        ShowToast(game, "STALL OPEN! SERVE THE NIGHT CROWD!", Palette::ACCENT_CYAN, 2.5f);
    }
}

struct MatchResult {
    std::array<bool, Config::MAX_ORDER_ITEMS> itemMatched{};
    int matchedCount = 0;
    bool exactMatch = false;
};

static MatchResult EvaluateTrayMatch(const std::vector<IngredientId>& tray,
                                     const std::vector<IngredientId>& order) {
    MatchResult res;
    std::array<int, INGREDIENT_COUNT> trayCounts{};
    for (IngredientId id : tray) {
        trayCounts[static_cast<int>(id)]++;
    }

    for (size_t i = 0; i < order.size() && i < Config::MAX_ORDER_ITEMS; ++i) {
        int idx = static_cast<int>(order[i]);
        if (trayCounts[idx] > 0) {
            trayCounts[idx]--;
            res.itemMatched[i] = true;
            res.matchedCount++;
        }
    }

    res.exactMatch = (tray.size() == order.size()) &&
                     (res.matchedCount == static_cast<int>(order.size()));
    return res;
}

static void TriggerMistake(GameData& game, const char* reason) {
    game.starsRemaining--;
    game.combo = 0;
    game.redFlashTimer = 0.38f;
    ShowToast(game, std::string(reason) + " -1 STAR!", Palette::ACCENT_RED, 2.2f);

    if (game.starsRemaining <= 0) {
        game.starsRemaining = 0;
        game.state = GameState::GAME_OVER;
    }
}

static void ServeCustomer(GameData& game, int slotIdx) {
    CustomerSlot& slot = game.slots[slotIdx];
    if (!slot.active) return;

    MatchResult match = EvaluateTrayMatch(game.tray, slot.order);
    if (!match.exactMatch) {
        TriggerMistake(game, "WRONG ORDER!");
        return;
    }

    // Calculate payout
    int basePay = 0;
    for (IngredientId id : slot.order) {
        basePay += INGREDIENTS[static_cast<int>(id)].basePrice;
    }

    float patienceRatio = slot.patience / slot.maxPatience;
    int speedTip = 0;
    if (slot.type == CustomerType::RUSH) {
        speedTip = (patienceRatio >= 0.45f) ? 14 : 7;
    } else if (slot.type == CustomerType::STRANGE) {
        speedTip = (patienceRatio >= 0.50f) ? 18 : 12;
    } else {
        speedTip = (patienceRatio >= 0.55f) ? 6 : 0;
    }

    game.combo++;
    if (game.combo > game.bestCombo) {
        game.bestCombo = game.combo;
    }
    int comboBonus = (game.combo - 1) * 4;
    int totalEarned = basePay + speedTip + comboBonus;

    game.cash += totalEarned;
    game.ordersServed++;
    game.tray.clear();

    // Remove served customer & schedule next spawn
    slot.active = false;
    float baseRespawn = std::max(0.7f, 2.6f - (game.chaosLevel - 1) * 0.32f);
    std::uniform_real_distribution<float> jitter(0.0f, 0.7f);
    slot.spawnCooldown = baseRespawn + jitter(game.rng);

    // Check Chaos Level escalation every 5 orders
    int newChaos = 1 + (game.ordersServed / Config::ORDERS_PER_CHAOS_LEVEL);
    if (newChaos > game.chaosLevel) {
        game.chaosLevel = newChaos;
        game.chaosBannerTimer = 2.4f;
        char buf[96];
        std::snprintf(buf, sizeof(buf), "CHAOS LEVEL %d! FASTER & WEIRDER!", game.chaosLevel);
        ShowToast(game, buf, Palette::ACCENT_PURPLE, 2.6f);
    } else {
        char buf[96];
        if (speedTip > 0) {
            std::snprintf(buf, sizeof(buf), "+$%d (TIP +$%d | COMBO x%d)", totalEarned, speedTip, game.combo);
        } else {
            std::snprintf(buf, sizeof(buf), "+$%d SERVED! (COMBO x%d)", totalEarned, game.combo);
        }
        ShowToast(game, buf, Palette::ACCENT_GREEN, 2.0f);
    }
}

static void AddIngredientToTray(GameData& game, IngredientId id) {
    game.buttonFlash[static_cast<int>(id)] = 0.18f;
    if (static_cast<int>(game.tray.size()) >= Config::MAX_TRAY_ITEMS) {
        game.trayWarnTimer = 0.35f;
        ShowToast(game, "TRAY FULL! (MAX 6 ITEMS)", Palette::BORDER_AMBER, 1.4f);
        return;
    }
    game.tray.push_back(id);
}

static void UpdatePlaying(GameData& game, float dt) {
    // Decay visual timers
    for (float& f : game.buttonFlash) {
        if (f > 0.0f) f = std::max(0.0f, f - dt);
    }
    if (game.trayWarnTimer > 0.0f) game.trayWarnTimer = std::max(0.0f, game.trayWarnTimer - dt);
    if (game.redFlashTimer > 0.0f) game.redFlashTimer = std::max(0.0f, game.redFlashTimer - dt);
    if (game.chaosBannerTimer > 0.0f) game.chaosBannerTimer = std::max(0.0f, game.chaosBannerTimer - dt);
    if (game.toast.timer > 0.0f) game.toast.timer = std::max(0.0f, game.toast.timer - dt);

    // Hotkeys 1-8 for ingredients (desktop keyboard convenience)
    for (int i = 0; i < INGREDIENT_COUNT; ++i) {
        if (IsKeyPressed(INGREDIENTS[i].hotkey)) {
            AddIngredientToTray(game, INGREDIENTS[i].id);
        }
    }

    // Backspace to trash tray
    if (IsKeyPressed(KEY_BACKSPACE)) {
        if (!game.tray.empty()) {
            game.tray.clear();
            ShowToast(game, "TRAY CLEARED", Palette::TEXT_MUTED, 1.2f);
        }
    }

    // Update customer patience and dynamic spawning
    int activeCount = 0;
    for (int i = 0; i < Config::MAX_SLOTS; ++i) {
        CustomerSlot& slot = game.slots[i];
        if (slot.active) {
            activeCount++;
            if (slot.appearAnim > 0.0f) {
                slot.appearAnim = std::max(0.0f, slot.appearAnim - dt * 4.0f);
            }
            slot.patience -= dt;
            if (slot.patience <= 0.0f) {
                slot.active = false;
                slot.spawnCooldown = std::max(0.8f, 2.2f - (game.chaosLevel - 1) * 0.25f);
                TriggerMistake(game, "CUSTOMER WALKED OUT!");
                if (game.state == GameState::GAME_OVER) return;
            }
        } else {
            slot.spawnCooldown -= dt;
            if (slot.spawnCooldown <= 0.0f) {
                SpawnCustomer(game, i);
                activeCount++;
            }
        }
    }

    // Ensure stall never sits completely empty for long
    if (activeCount == 0) {
        SpawnCustomer(game, 0);
    }
}

// -----------------------------------------------------------------------------
// Rendering (Virtual 1000x650 Canvas)
// -----------------------------------------------------------------------------

static void DrawBgmToggleButton(Vector2 mouse, bool clicked) {
    Rectangle bgmBtn = { 824, 21, 148, 46 };
    bool hovered = IsButtonHovered(mouse, bgmBtn, true);
    bool pressedDown = IsButtonPressedDown(mouse, bgmBtn, true);

    Rectangle drawBtn = bgmBtn;
    if (pressedDown) drawBtn.y += 2.0f;

    bool activeOn = !gApp.bgmMuted;
    Color fill = pressedDown ? Palette::PANEL_HOVER :
                 hovered ? Color{ 38, 44, 78, 255 } : Palette::PANEL_DARK;
    Color border = activeOn ? Palette::ACCENT_CYAN : Palette::ACCENT_RED;

    DrawRectangleRounded(drawBtn, 0.22f, 6, fill);
    DrawRectangleLinesEx(drawBtn, (hovered || pressedDown) ? 2.5f : 2.0f, border);

    // Small speaker primitive icon
    float sx = drawBtn.x + 18.0f;
    float sy = drawBtn.y + 23.0f;
    Color iconCol = activeOn ? Palette::ACCENT_CYAN : Palette::TEXT_MUTED;
    DrawRectangle(static_cast<int>(sx - 5), static_cast<int>(sy - 4), 5, 8, iconCol);
    DrawTriangle({ sx, sy - 4 }, { sx, sy + 4 }, { sx + 6, sy + 8 }, iconCol);
    DrawTriangle({ sx, sy - 4 }, { sx + 6, sy + 8 }, { sx + 6, sy - 8 }, iconCol);

    if (activeOn) {
        DrawLineEx({ sx + 9, sy - 4 }, { sx + 11, sy }, 1.8f, Palette::ACCENT_GREEN);
        DrawLineEx({ sx + 11, sy }, { sx + 9, sy + 4 }, 1.8f, Palette::ACCENT_GREEN);
    } else {
        DrawLineEx({ sx + 9, sy - 5 }, { sx + 15, sy + 5 }, 2.0f, Palette::ACCENT_RED);
        DrawLineEx({ sx + 15, sy - 5 }, { sx + 9, sy + 5 }, 2.0f, Palette::ACCENT_RED);
    }

    const char* label = activeOn ? "BGM ON" : "BGM OFF";
    Color textCol = activeOn ? Palette::TEXT_PRIMARY : Palette::ACCENT_RED;
    DrawText(label, static_cast<int>(drawBtn.x) + 42, static_cast<int>(drawBtn.y) + 10, 15, textCol);
#if defined(PLATFORM_WEB)
    DrawText("TAP AUDIO", static_cast<int>(drawBtn.x) + 42, static_cast<int>(drawBtn.y) + 28, 10, Palette::TEXT_MUTED);
#else
    DrawText("KEY [M]", static_cast<int>(drawBtn.x) + 42, static_cast<int>(drawBtn.y) + 28, 10, Palette::TEXT_MUTED);
#endif

    if (clicked && CheckCollisionPointRec(mouse, bgmBtn)) {
        ToggleBgmMute();
    }
}

static void DrawTopHud(const GameData& game) {
    Rectangle hudRec = { 16, 12, 968, 64 };
    DrawRectangleRounded(hudRec, 0.18f, 8, Palette::PANEL_SLATE);
    DrawRectangleLinesEx(hudRec, 2.0f, Palette::BORDER_AMBER);

    // Title & accent
    DrawText("MIDNIGHT SKEWER", 30, 24, 21, Palette::BORDER_AMBER);
    DrawText("NIGHT MARKET CHAOS", 31, 49, 11, Palette::ACCENT_CYAN);

    // Cash
    DrawRectangleRounded({ 250, 22, 108, 44 }, 0.2f, 6, Palette::PANEL_DARK);
    DrawText("CASH", 261, 27, 11, Palette::TEXT_MUTED);
    char cashBuf[32];
    std::snprintf(cashBuf, sizeof(cashBuf), "$%d", game.cash);
    DrawText(cashBuf, 261, 41, 19, Palette::ACCENT_GREEN);

    // Orders Served
    DrawRectangleRounded({ 366, 22, 94, 44 }, 0.2f, 6, Palette::PANEL_DARK);
    DrawText("SERVED", 377, 27, 11, Palette::TEXT_MUTED);
    char servedBuf[32];
    std::snprintf(servedBuf, sizeof(servedBuf), "%d", game.ordersServed);
    DrawText(servedBuf, 377, 41, 19, Palette::TEXT_PRIMARY);

    // Combo Multiplier
    DrawRectangleRounded({ 468, 22, 94, 44 }, 0.2f, 6, Palette::PANEL_DARK);
    DrawText("COMBO", 479, 27, 11, Palette::TEXT_MUTED);
    char comboBuf[32];
    std::snprintf(comboBuf, sizeof(comboBuf), "x%d", std::max(1, game.combo));
    Color comboCol = (game.combo >= 3) ? Palette::ACCENT_GOLD :
                     (game.combo >= 2) ? Palette::ACCENT_CYAN : Palette::TEXT_MUTED;
    if (game.combo == 0) std::snprintf(comboBuf, sizeof(comboBuf), "x0");
    DrawText(comboBuf, 479, 41, 19, comboCol);

    // Chaos Level
    Rectangle chaosBox = { 570, 22, 104, 44 };
    DrawRectangleRounded(chaosBox, 0.2f, 6, Palette::PANEL_DARK);
    if (game.chaosBannerTimer > 0.0f) {
        DrawRectangleLinesEx(chaosBox, 2.0f, Palette::ACCENT_PURPLE);
    }
    DrawText("CHAOS LV", 581, 27, 11, Palette::TEXT_MUTED);
    char chaosBuf[32];
    std::snprintf(chaosBuf, sizeof(chaosBuf), "LV.%d", game.chaosLevel);
    DrawText(chaosBuf, 581, 41, 19, Palette::ACCENT_PURPLE);

    // 3 Reputation Stars
    DrawRectangleRounded({ 682, 22, 130, 44 }, 0.2f, 6, Palette::PANEL_DARK);
    DrawText("REPUTATION", 697, 26, 10, Palette::TEXT_MUTED);
    for (int s = 0; s < Config::MAX_STRIKES; ++s) {
        Vector2 starCenter = { 705.0f + s * 39.0f, 51.0f };
        bool lit = (s < game.starsRemaining);
        Color fill = lit ? Palette::ACCENT_GOLD : Color{ 44, 48, 78, 255 };
        Color outline = lit ? Palette::BORDER_AMBER : Palette::BORDER_DIM;
        DrawStar(starCenter, 11.0f, 4.8f, fill, outline);
    }
}

static void DrawCustomerCards(GameData& game, Vector2 mouse, bool clicked) {
    constexpr float cardY = 88.0f;
    constexpr float cardW = 312.0f;
    constexpr float cardH = 278.0f;
    constexpr float gap = 16.0f;
    bool activePlay = (game.state == GameState::PLAYING);

    for (int i = 0; i < Config::MAX_SLOTS; ++i) {
        float cardX = 16.0f + i * (cardW + gap);
        Rectangle cardRec = { cardX, cardY, cardW, cardH };
        const CustomerSlot& slot = game.slots[i];

        if (!slot.active) {
            DrawRectangleRounded(cardRec, 0.08f, 8, Palette::PANEL_DARK);
            DrawRectangleLinesEx(cardRec, 2.0f, Palette::BORDER_DIM);
            DrawTextCentered("Waiting for customer...",
                             static_cast<int>(cardX + cardW / 2),
                             static_cast<int>(cardY + cardH / 2 - 10),
                             16, Palette::TEXT_MUTED);
            continue;
        }

        // Accent color per customer type
        Color typeColor = Palette::ACCENT_CYAN;
        const char* typeLabel = "NORMAL";
        if (slot.type == CustomerType::RUSH) {
            typeColor = Palette::ACCENT_RED;
            typeLabel = "RUSH";
        } else if (slot.type == CustomerType::STRANGE) {
            typeColor = Palette::ACCENT_PURPLE;
            typeLabel = "STRANGE";
        }

        MatchResult match = EvaluateTrayMatch(game.tray, slot.order);

        // Subtle spawn offset animation
        float yOffset = slot.appearAnim * 8.0f;
        Rectangle animRec = { cardX, cardY - yOffset, cardW, cardH };

        DrawRectangleRounded(animRec, 0.08f, 8, Palette::PANEL_SLATE);
        Color borderCol = match.exactMatch ? Palette::ACCENT_GREEN : typeColor;
        DrawRectangleLinesEx(animRec, match.exactMatch ? 2.5f : 2.0f, borderCol);

        int cx = static_cast<int>(animRec.x);
        int cy = static_cast<int>(animRec.y);

        // Top badge + Customer Name
        DrawRectangleRounded({ animRec.x + 12, animRec.y + 10, 74, 22 }, 0.3f, 4, typeColor);
        DrawTextCentered(typeLabel, cx + 49, cy + 15, 12, Palette::TEXT_DARK);
        DrawText(slot.name.c_str(), cx + 96, cy + 13, 16, Palette::TEXT_PRIMARY);

        // Funny 1-line quote (wrapped safely inside card)
        DrawTextWrapped(slot.quote.c_str(), cx + 14, cy + 38, 284, 12, 2, Palette::TEXT_MUTED);

        // Patience bar
        float ratio = std::max(0.0f, std::min(1.0f, slot.patience / slot.maxPatience));
        Color barColor = (ratio > 0.50f) ? Palette::ACCENT_GREEN :
                         (ratio > 0.25f) ? Palette::BORDER_AMBER : Palette::ACCENT_RED;

        Rectangle barBg = { animRec.x + 14, animRec.y + 68, 232, 12 };
        DrawRectangleRounded(barBg, 0.5f, 4, Palette::PANEL_DARK);
        if (ratio > 0.0f) {
            DrawRectangleRounded({ barBg.x, barBg.y, barBg.width * ratio, barBg.height },
                                 0.5f, 4, barColor);
        }
        char timeBuf[16];
        std::snprintf(timeBuf, sizeof(timeBuf), "%.1fs", std::max(0.0f, slot.patience));
        DrawText(timeBuf, cx + 254, cy + 67, 13, barColor);

        // Order Ticket Box
        Rectangle ticketRec = { animRec.x + 12, animRec.y + 88, 288, 132 };
        DrawRectangleRounded(ticketRec, 0.06f, 6, Palette::PANEL_DARK);
        DrawRectangleLinesEx(ticketRec, 1.0f, Palette::BORDER_DIM);

        for (size_t idx = 0; idx < slot.order.size(); ++idx) {
            const IngredientDef& def = INGREDIENTS[static_cast<int>(slot.order[idx])];
            int rowY = static_cast<int>(ticketRec.y) + 8 + static_cast<int>(idx) * 24;
            bool ok = match.itemMatched[idx];

            DrawCircle(cx + 28, rowY + 9, 6.0f, def.color);
            DrawText(def.name, cx + 42, rowY + 2, 15, ok ? Palette::TEXT_PRIMARY : Palette::TEXT_MUTED);

            if (def.isChaos) {
                DrawText("CHAOS", cx + 165, rowY + 4, 10, Palette::ACCENT_PURPLE);
            }

            if (ok) {
                DrawRectangleRounded({ animRec.x + 244, static_cast<float>(rowY), 46, 18 },
                                     0.3f, 4, { 26, 92, 58, 255 });
                DrawText("[OK]", cx + 252, rowY + 3, 12, Palette::ACCENT_GREEN);
            } else {
                DrawText("[  ]", cx + 252, rowY + 3, 12, Palette::BORDER_DIM);
            }
        }

        // SERVE button (kept spaced above the Tray / TRASH bar)
        Rectangle serveBtn = { animRec.x + 12, animRec.y + 226, 288, 40 };
        bool hovered = IsButtonHovered(mouse, serveBtn, activePlay);
        bool pressedDown = IsButtonPressedDown(mouse, serveBtn, activePlay);
        Rectangle drawBtn = serveBtn;
        if (pressedDown) drawBtn.y += 2.0f;

        Color btnFill = match.exactMatch
                            ? ((hovered || pressedDown) ? Color{ 72, 240, 150, 255 } : Palette::ACCENT_GREEN)
                            : ((hovered || pressedDown) ? Palette::PANEL_HOVER : Palette::PANEL_DARK);
        Color btnBorder = match.exactMatch ? Palette::ACCENT_GREEN :
                          (pressedDown ? Palette::ACCENT_CYAN : Palette::BORDER_DIM);
        Color btnTextCol = match.exactMatch ? Palette::TEXT_DARK :
                           (pressedDown ? Palette::TEXT_PRIMARY : Palette::TEXT_MUTED);
        const char* btnLabel = match.exactMatch ? "SERVE ORDER!" : "SERVE";

        DrawRectangleRounded(drawBtn, 0.2f, 6, btnFill);
        DrawRectangleLinesEx(drawBtn, 2.0f, btnBorder);
        DrawTextCentered(btnLabel, cx + 156, static_cast<int>(drawBtn.y) + 12, 17, btnTextCol);

        if (clicked && activePlay && CheckCollisionPointRec(mouse, serveBtn)) {
            ServeCustomer(game, i);
        }
    }
}

static void DrawTrayCounter(GameData& game, Vector2 mouse, bool clicked) {
    bool activePlay = (game.state == GameState::PLAYING);

    Rectangle trayBar = { 16, 378, 968, 66 };
    DrawRectangleRounded(trayBar, 0.14f, 8, Palette::PANEL_SLATE);
    Color barBorder = (game.trayWarnTimer > 0.0f) ? Palette::ACCENT_RED : Palette::BORDER_AMBER;
    DrawRectangleLinesEx(trayBar, 2.0f, barBorder);

    char labelBuf[32];
    std::snprintf(labelBuf, sizeof(labelBuf), "TRAY (%d/%d):",
                  static_cast<int>(game.tray.size()), Config::MAX_TRAY_ITEMS);
    DrawText(labelBuf, 28, 403, 16, Palette::BORDER_AMBER);

    // Draw up to 6 picked item pills with clear spacing before the TRASH button
    constexpr float pillStartX = 144.0f;
    constexpr float pillW = 104.0f;
    constexpr float pillH = 44.0f;
    constexpr float pillGap = 8.0f;

    for (int i = 0; i < Config::MAX_TRAY_ITEMS; ++i) {
        Rectangle pillRec = { pillStartX + i * (pillW + pillGap), 389.0f, pillW, pillH };
        if (i < static_cast<int>(game.tray.size())) {
            const IngredientDef& def = INGREDIENTS[static_cast<int>(game.tray[i])];
            bool pillHover = IsButtonHovered(mouse, pillRec, activePlay);
            bool pillDown = IsButtonPressedDown(mouse, pillRec, activePlay);
            Rectangle drawPill = pillRec;
            if (pillDown) drawPill.y += 1.5f;

            Color bg = (pillHover || pillDown) ? Color{ 55, 62, 108, 255 } : Palette::PANEL_DARK;

            DrawRectangleRounded(drawPill, 0.3f, 6, bg);
            DrawRectangleLinesEx(drawPill, 2.0f, def.color);
            DrawIngredientIcon(def.id, { drawPill.x + 18, drawPill.y + 22 }, 0.75f, def.color);
            DrawText(def.shortCode, static_cast<int>(drawPill.x) + 36, static_cast<int>(drawPill.y) + 15,
                     14, Palette::TEXT_PRIMARY);

            if (clicked && activePlay && CheckCollisionPointRec(mouse, pillRec)) {
                game.tray.erase(game.tray.begin() + i);
            }
        } else {
            DrawRectangleRounded(pillRec, 0.3f, 6, { 20, 22, 42, 180 });
            DrawRectangleLinesEx(pillRec, 1.0f, { 50, 56, 92, 180 });
        }
    }

    // Thumb-friendly TRASH button spaced cleanly away from SERVE and tray pills
    Rectangle trashBtn = { 840, 386, 132, 50 };
    bool trashHover = IsButtonHovered(mouse, trashBtn, activePlay);
    bool trashDown = IsButtonPressedDown(mouse, trashBtn, activePlay);
    Rectangle drawTrash = trashBtn;
    if (trashDown) drawTrash.y += 2.0f;

    Color trashBg = trashDown ? Color{ 195, 50, 74, 255 } :
                    trashHover ? Color{ 160, 42, 62, 255 } : Color{ 98, 30, 48, 255 };
    DrawRectangleRounded(drawTrash, 0.22f, 6, trashBg);
    DrawRectangleLinesEx(drawTrash, 2.0f, Palette::ACCENT_RED);
    DrawTextCentered("TRASH", 906, static_cast<int>(drawTrash.y) + 10, 16, Palette::TEXT_PRIMARY);
#if defined(PLATFORM_WEB)
    DrawTextCentered("CLEAR TRAY", 906, static_cast<int>(drawTrash.y) + 30, 10, Palette::TEXT_MUTED);
#else
    DrawTextCentered("[BACKSPACE]", 906, static_cast<int>(drawTrash.y) + 30, 10, Palette::TEXT_MUTED);
#endif

    if (clicked && activePlay && CheckCollisionPointRec(mouse, trashBtn)) {
        if (!game.tray.empty()) {
            game.tray.clear();
            ShowToast(game, "TRAY CLEARED", Palette::TEXT_MUTED, 1.2f);
        }
    }
}

static void DrawIngredientGrid(GameData& game, Vector2 mouse, bool clicked) {
    constexpr float startX = 16.0f;
    constexpr float startY = 456.0f;
    constexpr float btnW = 233.0f;
    constexpr float btnH = 70.0f;
    constexpr float gapX = 12.0f;
    constexpr float gapY = 10.0f;
    bool activePlay = (game.state == GameState::PLAYING);

    for (int i = 0; i < INGREDIENT_COUNT; ++i) {
        int row = i / 4;
        int col = i % 4;
        float bx = startX + col * (btnW + gapX);
        float by = startY + row * (btnH + gapY);

        const IngredientDef& def = INGREDIENTS[i];
        Rectangle btnRec = { bx, by, btnW, btnH };
        bool hovered = IsButtonHovered(mouse, btnRec, activePlay);
        bool pressedDown = IsButtonPressedDown(mouse, btnRec, activePlay);
        bool flashed = (game.buttonFlash[i] > 0.0f) || pressedDown;

        Rectangle drawRec = btnRec;
        if (flashed) {
            drawRec.y += 2.0f;
        }

        Color fill = flashed ? Palette::PANEL_HOVER :
                     hovered ? Color{ 38, 43, 78, 255 } : Palette::PANEL_SLATE;
        Color border = (flashed || hovered) ? def.color :
                       (def.isChaos ? Color{ 130, 78, 195, 255 } : Palette::BORDER_DIM);

        DrawRectangleRounded(drawRec, 0.16f, 6, fill);
        DrawRectangleLinesEx(drawRec, (flashed || hovered) ? 2.5f : 2.0f, border);

        // Left colored accent bar
        DrawRectangleRounded({ drawRec.x + 6, drawRec.y + 8, 6, btnH - 16 }, 0.5f, 4, def.color);

        // Icon
        DrawIngredientIcon(def.id, { drawRec.x + 38, drawRec.y + 35 }, 1.15f, def.color);

        // Name and Category
        DrawText(def.name, static_cast<int>(drawRec.x) + 64, static_cast<int>(drawRec.y) + 15,
                 19, Palette::TEXT_PRIMARY);
        DrawText(def.isChaos ? "CHAOS ITEM" : "CLASSIC",
                 static_cast<int>(drawRec.x) + 64, static_cast<int>(drawRec.y) + 41,
                 11, def.isChaos ? Palette::ACCENT_PURPLE : Palette::TEXT_MUTED);

        // Hotkey badge [1]..[8]
        Rectangle keyBadge = { drawRec.x + btnW - 36, drawRec.y + 10, 26, 22 };
        DrawRectangleRounded(keyBadge, 0.25f, 4, Palette::PANEL_DARK);
        DrawRectangleLinesEx(keyBadge, 1.0f, def.color);
        char keyBuf[4];
        std::snprintf(keyBuf, sizeof(keyBuf), "%d", i + 1);
        DrawTextCentered(keyBuf, static_cast<int>(keyBadge.x + 13), static_cast<int>(keyBadge.y + 5),
                         13, def.color);

        if (clicked && activePlay && CheckCollisionPointRec(mouse, btnRec)) {
            AddIngredientToTray(game, def.id);
        }
    }
}

static void DrawFooter(const GameData& game) {
    DrawRectangle(0, 616, Config::VIRTUAL_WIDTH, 34, Palette::PANEL_DARK);
    DrawLine(0, 616, Config::VIRTUAL_WIDTH, 616, Palette::BORDER_DIM);

#if defined(PLATFORM_WEB)
    DrawText("Tap Ingredients to Build  |  Tap SERVE to Deliver  |  Tap TRASH to Clear",
             18, 625, 14, Palette::TEXT_MUTED);
#else
    DrawText("[1-8] Pick  |  [Bksp] Trash  |  [M] Mute  |  [F11/Alt+Enter] Screen  |  [Esc] Exit",
             18, 625, 14, Palette::TEXT_MUTED);
#endif

    if (game.toast.timer > 0.0f) {
        int textW = MeasureText(game.toast.text.c_str(), 15);
        DrawRectangleRounded({ static_cast<float>(Config::VIRTUAL_WIDTH - textW - 34), 620,
                               static_cast<float>(textW + 20), 26 },
                             0.3f, 4, { 15, 18, 36, 230 });
        DrawText(game.toast.text.c_str(), Config::VIRTUAL_WIDTH - textW - 24, 626, 15, game.toast.color);
    }
}

static void DrawTitleOverlay(GameData& game, Vector2 mouse, bool clicked) {
    DrawRectangle(0, 0, Config::VIRTUAL_WIDTH, Config::VIRTUAL_HEIGHT, { 10, 11, 24, 210 });

    Rectangle modal = { 210, 110, 580, 430 };
    DrawRectangleRounded(modal, 0.08f, 10, Palette::PANEL_SLATE);
    DrawRectangleLinesEx(modal, 3.0f, Palette::BORDER_AMBER);

    DrawTextCentered("MIDNIGHT SKEWER", 500, 148, 44, Palette::BORDER_AMBER);
    DrawTextCentered("A chaotic night-market stall survival sim", 500, 203, 18, Palette::ACCENT_CYAN);

    // Mini instructions card
    Rectangle infoBox = { 255, 245, 490, 170 };
    DrawRectangleRounded(infoBox, 0.08f, 8, Palette::PANEL_DARK);
    DrawRectangleLinesEx(infoBox, 1.5f, Palette::BORDER_DIM);

    DrawText("HOW TO SURVIVE THE NIGHT SHIFT:", 280, 263, 15, Palette::ACCENT_GOLD);
    DrawText("- Tap ingredients (or press 1-8) to load your Tray.", 280, 291, 14, Palette::TEXT_PRIMARY);
    DrawText("- Match all items [OK] (any order), then tap SERVE.", 280, 316, 14, Palette::TEXT_PRIMARY);
    DrawText("- Every 5 orders raises CHAOS LEVEL: faster & wilder!", 280, 341, 14, Palette::ACCENT_PURPLE);
    DrawText("- 3 mistakes or walk-outs (0 Stars) closes your stall.", 280, 366, 14, Palette::ACCENT_RED);

    // OPEN STALL button (large tap target)
    Rectangle openBtn = { 350, 438, 300, 62 };
    bool hovered = IsButtonHovered(mouse, openBtn, true);
    bool pressedDown = IsButtonPressedDown(mouse, openBtn, true);
    Rectangle drawBtn = openBtn;
    if (pressedDown) drawBtn.y += 2.0f;

    Color btnCol = (hovered || pressedDown) ? Color{ 70, 238, 152, 255 } : Palette::ACCENT_GREEN;
    DrawRectangleRounded(drawBtn, 0.2f, 8, btnCol);
    DrawRectangleLinesEx(drawBtn, 2.5f, Palette::TEXT_PRIMARY);
    DrawTextCentered("OPEN STALL", 500, static_cast<int>(drawBtn.y) + 18, 25, Palette::TEXT_DARK);
#if defined(PLATFORM_WEB)
    DrawTextCentered("Tap OPEN STALL to begin", 500, 512, 12, Palette::TEXT_MUTED);
#else
    DrawTextCentered("Tap button or press ENTER / SPACE", 500, 512, 12, Palette::TEXT_MUTED);
#endif

    bool startTapped = clicked && CheckCollisionPointRec(mouse, openBtn);
#if !defined(PLATFORM_WEB)
    bool altHeld = IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT);
    bool startKey = (!altHeld && IsKeyPressed(KEY_ENTER)) || IsKeyPressed(KEY_SPACE);
#else
    bool startKey = false;
#endif
    if (startTapped || startKey) {
        ResetGame(game, GameState::PLAYING);
    }
}

static void DrawGameOverOverlay(GameData& game, Vector2 mouse, bool clicked) {
    DrawRectangle(0, 0, Config::VIRTUAL_WIDTH, Config::VIRTUAL_HEIGHT, { 12, 8, 22, 215 });

    Rectangle modal = { 240, 105, 520, 440 };
    DrawRectangleRounded(modal, 0.08f, 10, Palette::PANEL_SLATE);
    DrawRectangleLinesEx(modal, 3.0f, Palette::ACCENT_RED);

    DrawTextCentered("STALL CLOSED!", 500, 136, 40, Palette::ACCENT_RED);
    DrawTextCentered("You lost all 3 Reputation Stars.", 500, 186, 17, Palette::TEXT_MUTED);

    // Stats panel
    Rectangle statsBox = { 285, 226, 430, 190 };
    DrawRectangleRounded(statsBox, 0.08f, 8, Palette::PANEL_DARK);
    DrawRectangleLinesEx(statsBox, 1.5f, Palette::BORDER_DIM);

    auto drawStatRow = [](const char* label, const char* value, int y, Color valColor) {
        DrawText(label, 315, y, 18, Palette::TEXT_MUTED);
        int vw = MeasureText(value, 22);
        DrawText(value, 685 - vw, y - 2, 22, valColor);
    };

    char buf[32];
    std::snprintf(buf, sizeof(buf), "$%d", game.cash);
    drawStatRow("Total Cash Earned", buf, 249, Palette::ACCENT_GREEN);

    std::snprintf(buf, sizeof(buf), "%d", game.ordersServed);
    drawStatRow("Orders Served", buf, 291, Palette::TEXT_PRIMARY);

    std::snprintf(buf, sizeof(buf), "x%d", game.bestCombo);
    drawStatRow("Best Combo", buf, 333, Palette::ACCENT_GOLD);

    std::snprintf(buf, sizeof(buf), "LV.%d", game.chaosLevel);
    drawStatRow("Chaos Level Reached", buf, 375, Palette::ACCENT_PURPLE);

    // REOPEN STALL button (large tap target)
    Rectangle retryBtn = { 345, 438, 310, 62 };
    bool hovered = IsButtonHovered(mouse, retryBtn, true);
    bool pressedDown = IsButtonPressedDown(mouse, retryBtn, true);
    Rectangle drawBtn = retryBtn;
    if (pressedDown) drawBtn.y += 2.0f;

    Color btnCol = (hovered || pressedDown) ? Color{ 255, 188, 66, 255 } : Palette::BORDER_AMBER;
    DrawRectangleRounded(drawBtn, 0.2f, 8, btnCol);
    DrawRectangleLinesEx(drawBtn, 2.5f, Palette::TEXT_PRIMARY);
    DrawTextCentered("REOPEN STALL", 500, static_cast<int>(drawBtn.y) + 18, 24, Palette::TEXT_DARK);
#if defined(PLATFORM_WEB)
    DrawTextCentered("Tap REOPEN STALL to play again", 500, 512, 12, Palette::TEXT_MUTED);
#else
    DrawTextCentered("Tap button or press [R] to Restart", 500, 512, 12, Palette::TEXT_MUTED);
#endif

    bool retryTapped = clicked && CheckCollisionPointRec(mouse, retryBtn);
#if !defined(PLATFORM_WEB)
    bool retryKey = IsKeyPressed(KEY_R);
#else
    bool retryKey = false;
#endif
    if (retryTapped || retryKey) {
        ResetGame(game, GameState::PLAYING);
    }
}

// -----------------------------------------------------------------------------
// Frame Update & Draw
// -----------------------------------------------------------------------------

static void UpdateDrawFrame(void) {
    float dt = std::min(GetFrameTime(), 0.1f);

#if !defined(PLATFORM_WEB)
    bool altHeld = IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT);
    if (IsKeyPressed(KEY_F11) || (altHeld && IsKeyPressed(KEY_ENTER))) {
        ApplyBorderlessFullscreen(!gApp.isBorderless, gApp.isBorderless);
    }
    if (IsKeyPressed(KEY_M)) {
        ToggleBgmMute();
    }
#endif

    ViewportTransform vt = ComputeViewportTransform();
    Vector2 virtualMouse = GetVirtualMousePosition(vt);
    bool clicked = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);

#if defined(PLATFORM_WEB)
    // Start procedural AudioStream on first user gesture for mobile browser & TWA autoplay compliance
    if (gApp.bgmLoaded && !gApp.bgmStarted && clicked) {
        PlayAudioStream(gApp.bgmStream);
        SetAudioStreamVolume(gApp.bgmStream, gApp.bgmMuted ? 0.0f : Config::BGM_DEFAULT_VOLUME);
        gApp.bgmStarted = true;
    }
#endif

    // Refill procedural BGM AudioStream whenever processed
    if (gApp.bgmLoaded && gApp.bgmStarted) {
        while (IsAudioStreamProcessed(gApp.bgmStream)) {
            FillBgmBuffer(synthBuffer, Config::AUDIO_BUFFER_SIZE);
            UpdateAudioStream(gApp.bgmStream, synthBuffer, Config::AUDIO_BUFFER_SIZE);
        }
    }

    if (gApp.game.state == GameState::PLAYING) {
        UpdatePlaying(gApp.game, dt);
    }

    // 1. Render entire game to the virtual 1000x650 canvas
    BeginTextureMode(gApp.canvas);
    DrawNightMarketBackground();

    DrawTopHud(gApp.game);
    DrawCustomerCards(gApp.game, virtualMouse, clicked);
    DrawTrayCounter(gApp.game, virtualMouse, clicked);
    DrawIngredientGrid(gApp.game, virtualMouse, clicked);
    DrawFooter(gApp.game);

    if (gApp.game.redFlashTimer > 0.0f) {
        unsigned char alpha = static_cast<unsigned char>(130.0f * (gApp.game.redFlashTimer / 0.38f));
        DrawRectangle(0, 0, Config::VIRTUAL_WIDTH, Config::VIRTUAL_HEIGHT, { 255, 40, 60, alpha });
    }

    if (gApp.game.state == GameState::TITLE) {
        DrawTitleOverlay(gApp.game, virtualMouse, clicked);
    } else if (gApp.game.state == GameState::GAME_OVER) {
        DrawGameOverOverlay(gApp.game, virtualMouse, clicked);
    }

    // Always draw BGM toggle in top-right corner so it stays accessible on every screen
    DrawBgmToggleButton(virtualMouse, clicked);
    EndTextureMode();

    // 2. Present virtual canvas centered and scaled proportionally with dark indigo margins
    BeginDrawing();
    ClearBackground(Palette::BG_INDIGO);

    Rectangle srcRec = {
        0.0f,
        0.0f,
        static_cast<float>(gApp.canvas.texture.width),
        -static_cast<float>(gApp.canvas.texture.height)
    };
    Rectangle dstRec = {
        vt.offsetX,
        vt.offsetY,
        vt.destW,
        vt.destH
    };
    DrawTexturePro(gApp.canvas.texture, srcRec, dstRec, { 0.0f, 0.0f }, 0.0f, WHITE);
    EndDrawing();
}

// -----------------------------------------------------------------------------
// Entry Point
// -----------------------------------------------------------------------------

int main() {
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(Config::VIRTUAL_WIDTH, Config::VIRTUAL_HEIGHT, "Midnight Skewer");
    InitAudioDevice();

    SetAudioStreamBufferSizeDefault(Config::AUDIO_BUFFER_SIZE);
    gApp.bgmStream = LoadAudioStream(Config::AUDIO_SAMPLE_RATE, 16, 1);
    gApp.bgmLoaded = (gApp.bgmStream.buffer != nullptr);
    if (gApp.bgmLoaded) {
        SetAudioStreamVolume(gApp.bgmStream, Config::BGM_DEFAULT_VOLUME);
    }

#if defined(PLATFORM_WEB)
    SetExitKey(KEY_NULL);
#else
    CenterWindowOnCurrentMonitor(Config::VIRTUAL_WIDTH, Config::VIRTUAL_HEIGHT);
    SetTargetFPS(Config::TARGET_FPS);
    ApplyBorderlessFullscreen(true, gApp.isBorderless);
    if (gApp.bgmLoaded) {
        PlayAudioStream(gApp.bgmStream);
        gApp.bgmStarted = true;
    }
#endif

    gApp.canvas = LoadRenderTexture(Config::VIRTUAL_WIDTH, Config::VIRTUAL_HEIGHT);
    SetTextureFilter(gApp.canvas.texture, TEXTURE_FILTER_BILINEAR);

    ResetGame(gApp.game, GameState::TITLE);

#if defined(PLATFORM_WEB)
    emscripten_set_main_loop(UpdateDrawFrame, 0, 1);
#else
    while (!WindowShouldClose()) {
        UpdateDrawFrame();
    }
    if (gApp.bgmLoaded) {
        UnloadAudioStream(gApp.bgmStream);
    }
    UnloadRenderTexture(gApp.canvas);
    CloseAudioDevice();
    CloseWindow();
#endif

    return 0;
}