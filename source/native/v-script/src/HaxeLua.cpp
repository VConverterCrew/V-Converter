#include "HaxeLua.hpp"

#include "Haxe.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <set>

namespace vscript {

namespace {

constexpr int P_OR = 1;
constexpr int P_AND = 2;
constexpr int P_CMP = 3;
constexpr int P_CAT = 4;
constexpr int P_ADD = 5;
constexpr int P_MUL = 6;
constexpr int P_UN = 7;
constexpr int P_POW = 8;
constexpr int P_ATOM = 10;

struct Unsupported {
    std::string why;
};

struct Dropped {
    std::string what;
};

const std::set<std::string> kLuaKeywords = {"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if", "in", "local",
    "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};

const std::set<std::string> kPsychApi = {"makeLuaSprite", "makeAnimatedLuaSprite", "makeLuaText", "addLuaSprite", "addLuaText", "removeLuaSprite",
    "removeLuaText", "setProperty", "getProperty", "setPropertyFromClass", "getPropertyFromClass", "callMethod", "callMethodFromClass", "playAnim",
    "addAnimationByPrefix", "addAnimationByIndices", "addAnimation", "addOffset", "scaleObject", "setScrollFactor", "setGraphicSize", "updateHitbox",
    "screenCenter", "loadGraphic", "loadFrames", "makeGraphic", "setObjectCamera", "startTween", "doTweenColor", "cancelTween", "runTimer", "cancelTimer",
    "playSound", "playMusic", "stopSound", "pauseSound", "resumeSound", "setSoundVolume", "soundFadeIn", "soundFadeOut", "cameraFlash", "cameraShake",
    "cameraFade", "characterDance", "getRandomInt", "getRandomFloat", "getRandomBool", "debugPrint", "runHaxeCode", "keyboardJustPressed",
    "keyboardPressed", "keyboardReleased", "mouseClicked", "mousePressed", "mouseReleased", "getMouseX", "getMouseY", "getSongPosition",
    "luaSpriteExists", "getColorFromHex", "setTextSize", "setTextString", "setTextFont", "setTextColor", "setTextAlignment", "setTextBorder",
    "getPropertyFromGroup", "setPropertyFromGroup", "close", "startVideo", "endSong", "makeFlxAnimateSprite", "precacheImage", "precacheSound",
    "triggerEvent", "cameraSetTarget", "setHealth", "getHealth", "addHealth"};

const std::set<std::string> kVSliceCallbacks = {"onCreate", "onUpdate", "onBeatHit", "onStepHit", "onCountdownStart", "onCountdownStep",
    "onCountdownEnd", "onSongStart", "onSongEnd", "onNoteHit", "onNoteMiss", "onNoteGhostMiss", "onNoteIncoming", "onSongEvent", "onPause",
    "onResume", "onGameOver", "onDestroy", "handleEvent", "getTitle", "getEventSchema", "new", "onScriptEvent", "onSongLoaded", "onSongRetry",
    "onNoteHoldDrop", "onStateChangeBegin", "onStateChangeEnd", "onSubStateOpenBegin", "onSubStateOpenEnd", "onSubStateCloseBegin",
    "onSubStateCloseEnd", "onFocusLost", "onFocusGained", "onAdd", "onDialogueStart", "onDialogueLine", "onDialogueEnd", "onDialogueSkip",
    "onDialogueCompleteLine", "onDialogueTyping", "onDialogueTypingComplete",
    "onCutsceneStart", "onCutsceneNext", "onCutscenePause", "onCutsceneResume", "onCutsceneSkip", "onCutsceneRestart", "onCutsceneEnd", "onCutsceneQueueStart", "onCutsceneQueueCycled", "onCutsceneQueueEnd",
    "buildStage", "fetchAssetPaths", "onAnimationFinished", "onAnimationFrame", "onNoteHoldRelease"};

std::string luaStr(const std::string& text) {
    std::string out = "'";
    for (unsigned char c : text) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '\'': out += "\\'"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20 || c == 0x7F) {
                    char buffer[8];
                    std::snprintf(buffer, sizeof buffer, "\\%03d", c);
                    out += buffer;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out + "'";
}

std::string numText(double value) {
    if (std::isinf(value)) return value > 0 ? "math.huge" : "-math.huge";
    if (std::floor(value) == value && std::fabs(value) < 1e15) {
        char buffer[32];
        std::snprintf(buffer, sizeof buffer, "%.0f", value);
        return buffer;
    }
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%.15g", value);
    return buffer;
}

std::string lastSegment(const std::string& path) {
    size_t dot = path.rfind('.');
    return dot == std::string::npos ? path : path.substr(dot + 1);
}

bool isIdent(const std::string& s) {
    if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_')) return false;
    for (char c : s) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) return false;
    return true;
}

enum class VK { Lua, Obj, Game, Cls, Ns, Event, Stage };

struct Seg {
    bool lit = true;
    std::string text;
};

struct Val {
    VK k = VK::Lua;
    std::string lua;
    int prec = P_ATOM;
    std::vector<Seg> segs;
    std::string cls;
    std::string path;
    bool str = false;
    bool arr = false;
    bool map = false;
    bool spr = false;
    bool sprArr = false;
    bool text = false;
    bool isNum = false;
    bool call = false;
    bool none = false;
    bool hx = false;
    bool shader = false;
    std::string dead;
    std::string hex;
    std::string tagKind;
    std::string guard;
    std::string bare;
    std::string elem;
};

const std::set<std::string> kHaxeGlobals = {"FlxG", "FlxMath", "FlxSprite", "FlxText", "FlxCamera", "PsychCamera", "FlxTimer", "FlxTween", "FlxEase",
    "FlxColor", "Countdown", "PlayState", "Paths", "Conductor", "ClientPrefs", "Achievements", "Character", "Alphabet", "Note", "CustomSubstate",
    "FlxRuntimeShader", "ErrorHandledRuntimeShader", "ShaderFilter", "StringTools", "FlxAnimate", "Type", "File", "FileSystem", "Std", "Math",
    "Reflect", "String", "Array", "Map", "Date", "Xml", "Json", "EReg", "StringBuf", "Lambda", "List", "Class", "Dynamic", "Int", "Float", "Bool",
    "Void", "Null", "Any", "Enum", "Sys", "X", "Y", "XY", "NONE"};

const std::map<std::string, std::string> kHaxePaths = {{"FlxBackdrop", "flixel.addons.display.FlxBackdrop"},
    {"FunkinBackdrop", "flixel.addons.display.FlxBackdrop"}, {"FlxTiledSprite", "flixel.addons.display.FlxTiledSprite"},
    {"FunkinTiledSprite", "flixel.addons.display.FlxTiledSprite"}, {"FlxGridOverlay", "flixel.addons.display.FlxGridOverlay"},
    {"FlxPieDial", "flixel.addons.display.FlxPieDial"}, {"FlxTrail", "flixel.addons.effects.FlxTrail"},
    {"FlxTypeText", "flixel.addons.text.FlxTypeText"}, {"FlxGroup", "flixel.group.FlxGroup"}, {"FlxTypedGroup", "flixel.group.FlxTypedGroup"},
    {"FlxSpriteGroup", "flixel.group.FlxSpriteGroup"}, {"FlxTypedSpriteGroup", "flixel.group.FlxTypedSpriteGroup"},
    {"FlxPoint", "flixel.math.FlxPoint"}, {"FlxRect", "flixel.math.FlxRect"}, {"FlxSound", "flixel.sound.FlxSound"},
    {"FlxFlicker", "flixel.effects.FlxFlicker"}, {"FlxBar", "flixel.ui.FlxBar"}, {"FlxGradient", "flixel.util.FlxGradient"},
    {"FlxSpriteUtil", "flixel.util.FlxSpriteUtil"}, {"FlxStringUtil", "flixel.util.FlxStringUtil"}, {"FlxSort", "flixel.util.FlxSort"},
    {"FlxObject", "flixel.FlxObject"}, {"FlxBasic", "flixel.FlxBasic"}, {"FlxGraphic", "flixel.graphics.FlxGraphic"},
    {"FlxAtlasFrames", "flixel.graphics.frames.FlxAtlasFrames"}, {"BitmapData", "openfl.display.BitmapData"}, {"Bitmap", "openfl.display.Bitmap"},
    {"Rectangle", "openfl.geom.Rectangle"}, {"Matrix", "openfl.geom.Matrix"}, {"BlurFilter", "openfl.filters.BlurFilter"},
    {"GlowFilter", "openfl.filters.GlowFilter"}, {"ColorMatrixFilter", "openfl.filters.ColorMatrixFilter"},
    {"DropShadowFilter", "openfl.filters.DropShadowFilter"}, {"ColorTransform", "openfl.geom.ColorTransform"}, {"HealthIcon", "objects.HealthIcon"},
    {"StrumNote", "objects.StrumNote"}, {"NoteSplash", "objects.NoteSplash"}, {"BGSprite", "objects.BGSprite"}, {"TankmenBG", "states.stages.objects.TankmenBG"},
    {"CoolUtil", "backend.CoolUtil"}, {"Highscore", "backend.Highscore"}, {"Song", "backend.Song"}, {"Controls", "backend.Controls"},
    {"GameOverSubstate", "substates.GameOverSubstate"}, {"PauseSubState", "substates.PauseSubState"}, {"MusicBeatState", "backend.MusicBeatState"}};

const std::set<std::string> kPlayFields = {
    "active", "alive", "allowDebugKeys", "autoUpdateRPC", "bgColor", "botplaySine", "botplayTxt", "boyfriend", "boyfriendCameraOffset",
    "boyfriendGroup", "boyfriendIdleTime", "boyfriendIdled", "boyfriendMap", "camFollow", "camGame", "camHUD", "camOther", "camZooming",
    "camZoomingDecay", "camZoomingMult", "camera", "cameraSpeed", "cameraTwn", "cameras", "canPause", "canReset", "canResync", "combo", "comboGroup",
    "countdownGo", "countdownReady", "countdownSet", "cpuControlled", "curBeat", "curDecBeat", "curDecStep", "curSection", "curSong", "curStep",
    "dad", "dadGroup", "dadMap", "defaultCamZoom", "destroySubStates", "detailsPausedText", "detailsText", "dialogueCount", "endCallback",
    "endingSong", "eventNotes", "eventsPushed", "exists", "finishTimer", "freezeCamera", "gameOverTimer", "generatedMusic", "gf", "gfGroup", "gfMap",
    "gfSpeed", "girlfriendCameraOffset", "grpNoteSplashes", "guitarHeroSustains", "health", "healthBar", "healthGain", "healthLoss", "hscriptArray",
    "iconP1", "iconP2", "iconsAnimations", "inCutscene", "inst", "instakillOnMiss", "introSoundsSuffix", "isCameraOnForcedPos", "isDead", "keysArray",
    "keysPressed", "lastBeatHit", "lastStepHit", "luaDebugGroup", "maxSize", "noteGroup", "noteKillOffset", "noteTypes", "notes",
    "opponentCameraOffset", "opponentStrums", "opponentVocals", "paused", "persistentDraw", "persistentUpdate", "playbackRate", "playerStrums",
    "practiceMode", "pressMissDamage", "psychDialogue", "ratingFC", "ratingName", "ratingPercent", "ratingsData", "runtimeShaders", "scoreTxt",
    "scoreTxtTween", "showCombo", "showComboNum", "showRating", "singAnimations", "skipArrowStartTween", "skipCountdown", "songHits", "songLength",
    "songMisses", "songName", "songPercent", "songScore", "songSpeed", "songSpeedTween", "songSpeedType", "spawnTime", "stages", "startCallback",
    "startTimer", "startedCountdown", "startingSong", "stepsToDo", "storyDifficultyText", "strumLineNotes", "strumsBlocked", "timeBar", "timeTxt",
    "totalColumns", "totalNotesHit", "totalPlayed", "transitioning", "uiGroup", "unspawnNotes", "updateTime", "variables", "videoCutscene", "visible",
    "vocals"};

const std::set<std::string> kPlayMethods = {
    "KillNotes", "RecalculateRating", "add", "addBehindBF", "addBehindDad", "addBehindGF", "addCharacterToList", "addTextToDebug", "any", "beatHit",
    "cacheCountdown", "cachePopUpScore", "callOnHScript", "callOnLuas", "callOnScripts", "characterBopper", "checkEventNote", "checkForAchievement",
    "clear", "clearNotesBefore", "closeSubState", "countDead", "countLiving", "create", "createCountdownSprite", "createRuntimeShader", "destroy",
    "doDeathCheck", "doScoreBop", "draw", "endSong", "eventEarlyTrigger", "eventPushed", "eventPushedUnique", "every", "finishSong", "forEach",
    "forEachAlive", "forEachDead", "forEachExists", "forEachOfType", "fullComboFunction", "generateSong", "generateStaticArrows", "getBeatsOnSection",
    "getCameras", "getCamerasLegacy", "getDefaultCamera", "getFirst", "getFirstAlive", "getFirstAvailable", "getFirstDead", "getFirstExisting",
    "getFirstHelper", "getFirstIndex", "getFirstNull", "getLast", "getLastIndex", "getLuaObject", "getRandom", "goodNoteHit", "hasNext",
    "initHScript", "initLuaShader", "initPsychCamera", "insert", "invalidateNote", "iterator", "keyPressed", "keyReleased", "keyValueIterator",
    "keysCheck", "kill", "killMembers", "makeEvent", "moveCamera", "moveCameraSection", "moveCameraToGirlfriend", "next", "noteMiss",
    "noteMissCommon", "noteMissPress", "onFocus", "onFocusLost", "onKeyPress", "onKeyRelease", "onMemberAdd", "onMemberRemove", "onResize",
    "openCharacterEditor", "openChartEditor", "openPauseMenu", "openSubState", "opponentNoteHit", "playerDance", "popUpScore", "recycle",
    "reloadHealthBarColors", "remove", "replace", "resetRPC", "resetSubState", "resyncVocals", "revive", "reviveMembers", "rollbackSection",
    "sectionHit", "setOnHScript", "setOnLuas", "setOnScripts", "setSongTime", "skipDialogue", "sort", "spawnNoteSplash", "spawnNoteSplashOnNote",
    "stagesFunc", "startAndEnd", "startCharacterPos", "startCharacterScripts", "startCountdown", "startDialogue", "startHScriptsNamed",
    "startLuasNamed", "startNextDialogue", "startOutro", "startSong", "startVideo", "stepHit", "strumPlayAnim", "toString", "triggerEvent",
    "tryUpdate", "tweenCamIn", "update", "updateBeat", "updateCurStep", "updateIconsPosition", "updateIconsScale", "updateScore", "updateScoreText",
    "updateSection"};

const std::set<std::string> kSpriteMembers = {"alpha", "visible", "animation", "scrollFactor", "shader", "getCameraPosition", "cameraFocusPoint", "useRenderTexture", "characterType", "danceEvery", "hasDanced", "playAnimation", "playAnim", "angle", "flipX", "flipY", "zIndex", "updateHitbox",
    "loadGraphic", "makeGraphic", "playAnimation", "playAnim", "cameras", "camera", "scale", "antialiasing", "velocity", "acceleration", "screenCenter",
    "frames", "offset", "origin", "setGraphicSize", "blend", "clipRect", "getMidpoint", "kill", "revive", "destroy", "holdTimer", "loadSparrow",
    "loadTexture", "loadTextureAtlas", "setPosition", "getGraphicMidpoint", "pixelPerfectRender", "active"};

const std::set<std::string> kPlainNew = {"FlxTimer", "Map", "StringMap", "IntMap", "ObjectMap", "Array", "FlxPoint", "FlxTween", "String", "Date",
    "EReg", "StringBuf", "List", "Paths"};

bool missingPath(const std::string& path) {
    static const std::set<std::string> known = {"funkin.play.PlayState", "funkin.Conductor", "funkin.Paths", "funkin.assets.Paths",
        "funkin.graphics.FunkinSprite", "funkin.Preferences", "funkin.audio.FunkinSound", "funkin.util.Constants", "funkin.util.MathUtil",
        "funkin.FunkinMemory", "funkin.util.HapticUtil", "funkin.graphics.FunkinBackdrop", "funkin.graphics.shaders.AdjustColorShader",
        "funkin.util.WindowUtil", "funkin.play.cutscene.VideoCutscene", "funkin.save.Save", "funkin.Highscore", "funkin.play.Countdown",
        "funkin.backend.shaders.CustomShader", "funkin.backend.shaders.FunkinShader", "funkin.backend.utils.CoolUtil", "funkin.game.PlayState",
        "funkin.backend.system.Conductor", "funkin.options.Options", "funkin.backend.assets.Paths", "funkin.backend.FunkinText",
        "funkin.backend.FunkinSprite", "funkin.play.PauseSubState", "funkin.play.GameOverSubState", "funkin.game.GameOverSubstate",
        "funkin.menus.PauseSubState", "funkin.game.HealthIcon", "funkin.game.Character", "funkin.play.character.CharacterType"};
    if (known.count(path)) return false;
    return path.compare(0, 7, "funkin.") == 0 || path.compare(0, 8, "gameplay") == 0;
}

std::string preprocess(const std::string& source) {
    static const std::set<std::string> defined = {"desktop", "sys", "cpp", "windows", "MODS_ALLOWED", "LUA_ALLOWED", "HSCRIPT_ALLOWED", "ACHIEVEMENTS_ALLOWED",
        "VIDEOS_ALLOWED", "FEATURE_VIDEO_PLAYBACK", "FEATURE_MOD", "FEATURE_POLYMOD_MODS", "POLYMOD", "hscript", "native", "openfl", "lime", "flixel"};
    std::string out = source;
    struct Frame {
        bool parent;
        bool taken;
        bool on;
    };
    std::vector<Frame> stack;
    auto active = [&] { return stack.empty() || stack.back().on; };
    auto blank = [&](size_t from, size_t to) {
        for (size_t k = from; k < to && k < out.size(); k++) if (out[k] != '\n') out[k] = ' ';
    };
    size_t i = 0;
    auto condition = [&](bool& value) {
        std::function<bool()> orExpr;
        auto space = [&] { while (i < source.size() && (source[i] == ' ' || source[i] == '\t')) i++; };
        auto word = [&] {
            size_t start = i;
            while (i < source.size() && (std::isalnum(static_cast<unsigned char>(source[i])) || source[i] == '_' || source[i] == '.' || source[i] == '-')) i++;
            return source.substr(start, i - start);
        };
        std::function<bool()> atom = [&]() -> bool {
            space();
            if (i >= source.size()) return false;
            if (source[i] == '!') {
                i++;
                return !atom();
            }
            if (source[i] == '(') {
                i++;
                bool v = orExpr();
                space();
                if (i < source.size() && source[i] == ')') i++;
                return v;
            }
            std::string name = word();
            if (name.empty()) {
                if (i < source.size() && source[i] == '"') {
                    i++;
                    while (i < source.size() && source[i] != '"') i++;
                    i++;
                }
                return false;
            }
            size_t save = i;
            space();
            if (i < source.size() && (source[i] == '>' || source[i] == '<' || source.compare(i, 2, "==") == 0 || source.compare(i, 2, "!=") == 0)) {
                bool less = source[i] == '<' || source.compare(i, 2, "!=") == 0;
                while (i < source.size() && (source[i] == '>' || source[i] == '<' || source[i] == '=' || source[i] == '!')) i++;
                atom();
                return !less;
            }
            i = save;
            return name == "true" || defined.count(name) > 0;
        };
        std::function<bool()> andExpr = [&]() -> bool {
            bool v = atom();
            for (;;) {
                size_t save = i;
                space();
                if (source.compare(i, 2, "&&") != 0) {
                    i = save;
                    return v;
                }
                i += 2;
                bool rhs = atom();
                v = v && rhs;
            }
        };
        orExpr = [&]() -> bool {
            bool v = andExpr();
            for (;;) {
                size_t save = i;
                space();
                if (source.compare(i, 2, "||") != 0) {
                    i = save;
                    return v;
                }
                i += 2;
                bool rhs = andExpr();
                v = v || rhs;
            }
        };
        value = atom();
    };
    while (i < source.size()) {
        char c = source[i];
        size_t start = i;
        if (c == '"' || c == '\'') {
            i++;
            while (i < source.size() && source[i] != c) i += source[i] == '\\' ? 2 : 1;
            i = std::min(i + 1, source.size());
            if (!active()) blank(start, i);
            continue;
        }
        if (c == '/' && i + 1 < source.size() && (source[i + 1] == '/' || source[i + 1] == '*')) {
            if (source[i + 1] == '/') {
                while (i < source.size() && source[i] != '\n') i++;
            } else {
                size_t end = source.find("*/", i + 2);
                i = end == std::string::npos ? source.size() : end + 2;
            }
            if (!active()) blank(start, i);
            continue;
        }
        if (c == '#' && i + 1 < source.size() && std::isalpha(static_cast<unsigned char>(source[i + 1]))) {
            i++;
            size_t w = i;
            while (i < source.size() && std::isalpha(static_cast<unsigned char>(source[i]))) i++;
            std::string name = source.substr(w, i - w);
            if (name == "if") {
                bool value = false;
                bool parent = active();
                condition(value);
                stack.push_back({parent, value, parent && value});
            } else if (name == "elseif" || name == "else") {
                bool value = true;
                if (name == "elseif") condition(value);
                if (!stack.empty()) {
                    Frame& f = stack.back();
                    f.on = f.parent && !f.taken && value;
                    f.taken = f.taken || value;
                }
            } else if (name == "end") {
                if (!stack.empty()) stack.pop_back();
            } else {
                while (i < source.size() && source[i] != '\n') i++;
            }
            blank(start, i);
            continue;
        }
        if (!active() && c != '\n') out[i] = ' ';
        i++;
    }
    return out;
}

Val lua(const std::string& code, int prec = P_ATOM) {
    Val v;
    v.lua = code;
    v.prec = prec;
    return v;
}

Val callVal(const std::string& code) {
    Val v = lua(code);
    v.call = true;
    return v;
}

Val strVal(const std::string& code, int prec = P_ATOM) {
    Val v = lua(code, prec);
    v.str = true;
    return v;
}

Val numVal(const std::string& code, int prec = P_ATOM) {
    Val v = lua(code, prec);
    v.isNum = true;
    return v;
}

Val noneVal() {
    Val v;
    v.none = true;
    return v;
}

Val objLit(const std::string& tag) {
    Val v;
    v.k = VK::Obj;
    v.segs.push_back({true, tag});
    return v;
}

Val objExpr(const std::string& expr) {
    Val v;
    v.k = VK::Obj;
    v.segs.push_back({false, expr});
    return v;
}

Val ns(const std::string& name) {
    Val v;
    v.k = VK::Ns;
    v.cls = name;
    return v;
}

Val gameRoot() {
    Val v;
    v.k = VK::Game;
    return v;
}

Val gameProp(const std::string& name) {
    Val v;
    v.k = VK::Game;
    v.segs.push_back({true, name});
    return v;
}

Val clsVal(const std::string& cls) {
    Val v;
    v.k = VK::Cls;
    v.cls = cls;
    return v;
}

struct Sym {
    std::string lua;
    bool spr = false;
    bool lit = false;
    bool str = false;
    bool arr = false;
    bool map = false;
    bool sprArr = false;
    bool text = false;
    std::string kind;
    std::string extra;
    std::string elem;
    bool hx = false;
    bool shader = false;
    bool num = false;
    std::string dead;
    std::shared_ptr<Val> bound;
};

struct Out {
    std::vector<std::string> lines;
    int depth = 0;

    void line(const std::string& text) {
        size_t start = 0;
        for (;;) {
            size_t nl = text.find('\n', start);
            std::string part = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
            if (part.empty()) lines.emplace_back();
            else lines.push_back(std::string(static_cast<size_t>(depth) * 2, ' ') + part);
            if (nl == std::string::npos) break;
            start = nl + 1;
        }
    }
    void open(const std::string& text) {
        line(text);
        depth++;
    }
    void close(const std::string& text = "end") {
        depth--;
        line(text);
    }
    void append(const Out& other) {
        for (const std::string& l : other.lines) lines.push_back(l);
    }
};

struct Callback {
    std::string name;
    std::vector<std::string> params;
    std::vector<std::string> head;
    std::vector<std::vector<std::string>> bodies;
};

struct CbSpec {
    std::string psych;
    std::vector<std::string> params;
    std::string event;
    bool cancel = false;
    int mustPress = -1;
    bool prepend = false;
};

class Translator {
public:
    Translator(const std::string& source, const HaxeLuaOptions& options) : src_(source), opt_(options) {}

    HaxeLuaResult run() {
        HaxeLuaResult result;
        try {
            script_ = parseHaxe(src_);
        } catch (const HaxeError& e) {
            result.issues.push_back({e.line, std::string("Haxe syntax error: ") + e.what()});
            return result;
        }
        codename_ = opt_.engine == "codename" || !script_.hasClass;
        className_ = script_.hasClass ? script_.className : baseName(opt_.fileName);
        uniq_ = sanitize(className_.empty() ? "Script" : className_);
        kind_ = detectKind();
        for (const std::string& imp : script_.imports) {
            std::string path = imp;
            std::string alias;
            size_t as = imp.find(" as ");
            if (as != std::string::npos) {
                path = imp.substr(0, as);
                alias = imp.substr(as + 4);
            }
            if (path.empty() || path.back() == '*') continue;
            imports_[alias.empty() ? lastSegment(path) : alias] = path;
        }
        targetId_ = detectTarget();
        if (targetId_.empty()) targetId_ = opt_.id.empty() ? className_ : opt_.id;
        readEventInfo();
        prepass();
        build();
        result.ok = true;
        result.source = assemble();
        reportDead();
        result.kind = kind_;
        result.className = className_;
        result.targetId = targetId_;
        result.title = title_;
        result.schema = schemaNames_;
        for (const std::string& name : order_) result.callbacks.push_back(name);
        result.issues = issues_;
        result.fallbacks = fallbacks_;
        return result;
    }

private:
    const std::string& src_;
    HaxeLuaOptions opt_;
    HxScript script_;
    bool codename_ = false;
    std::string className_;
    std::string uniq_;
    std::string kind_;
    std::string targetId_;
    std::string title_;
    std::vector<std::string> schemaNames_;
    std::vector<std::string> schemaTypes_;
    std::map<std::string, std::string> imports_;
    std::vector<Issue> issues_;
    std::set<std::string> issueKeys_;
    int fallbacks_ = 0;
    int currentLine_ = 0;

    std::map<std::string, Sym> fields_;
    std::vector<std::string> fieldOrder_;
    std::map<std::string, std::string> fieldInit_;
    std::vector<std::pair<std::string, HxPtr>> lateInit_;
    std::map<std::string, std::string> methods_;
    std::vector<std::map<std::string, Sym>> scopes_;
    std::set<std::string> helpers_;
    std::set<std::string> varModeFields_;
    std::map<std::string, int> creations_;
    std::vector<std::string> animations_;
    std::set<std::string> usedTags_;

    std::map<std::string, Callback> callbacks_;
    std::vector<std::string> order_;
    std::vector<std::string> methodText_;

    std::vector<std::string>* pre_ = nullptr;
    std::string wantTag_;
    int loopDepth_ = 0;
    int counter_ = 0;
    bool inCreate_ = false;
    bool cancelable_ = false;
    bool cancelUsed_ = false;
    bool inCallback_ = false;
    std::vector<std::string> continueLabels_;
    std::vector<bool> continueUsed_;
    std::map<std::string, std::string> eventMap_;
    std::string eventKind_;
    std::string eventCall_;
    int mustPress_ = -1;
    std::map<std::string, int> valueIndex_;
    std::set<std::string> spriteMethods_;
    std::set<std::string> spriteNames_;
    std::map<std::string, std::string> deadWhy_;
    std::map<std::string, int> deadUses_;
    std::set<std::string> registered_;
    bool bridge_ = false;
    bool numTweens_ = false;
    bool shaderTweens_ = false;
    bool sounds_ = false;
    bool layered_ = false;
    bool tweenUpdates_ = false;
    bool tweenStarts_ = false;
    bool adjust_ = false;
    bool tweens_ = false;
    bool tweenEvents_ = false;
    bool timers_ = false;
    bool usesSelf_ = false;
    bool nullCheck_ = false;
    bool inHeld_ = false;
    std::map<std::string, std::string> zIndex_;

    static std::string baseName(const std::string& file) {
        std::string name = file;
        size_t slash = name.find_last_of("/\\");
        if (slash != std::string::npos) name = name.substr(slash + 1);
        size_t dot = name.find('.');
        if (dot != std::string::npos) name = name.substr(0, dot);
        return name;
    }

    static std::string sanitize(const std::string& text) {
        std::string out;
        for (char c : text) out += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
        if (out.empty() || std::isdigit(static_cast<unsigned char>(out[0]))) out = "s" + out;
        return out;
    }

    static std::string safe(const std::string& name) {
        if (kLuaKeywords.count(name)) return name + "_";
        return name;
    }

    void issue(int line, const std::string& message) {
        if (line == 0) line = currentLine_;
        std::string key = std::to_string(line) + message;
        if (!issueKeys_.insert(key).second) return;
        issues_.push_back({line, message});
    }

    std::string detectKind() {
        if (!script_.hasClass) return "script";
        std::string parent = lastSegment(script_.parent);
        if (parent == "Module") return "module";
        if (parent == "Song") return "song";
        if (parent == "Stage") return "stage";
        if (parent == "SongEvent") return "event";
        if (parent == "NoteKind") return "notekind";
        if (parent == "BaseCharacter" || parent == "SparrowCharacter" || parent == "MultiSparrowCharacter" || parent == "PackerCharacter" ||
            parent == "AnimateAtlasCharacter" || parent == "MultiAnimateAtlasCharacter")
            return "character";
        return "other";
    }

    bool self() const { return kind_ == "character" || (codename_ && opt_.character); }

    std::string detectTarget() {
        for (const HxMember& m : script_.members) {
            if (m.name != "new" || !m.isFunction) continue;
            for (const HxPtr& s : m.body) {
                if (s->k == HxK::Call && s->a && s->a->k == HxK::Super && !s->list.empty() && s->list[0]->k == HxK::Str) return s->list[0]->s;
            }
        }
        return "";
    }

    void walk(const HxPtr& n, const std::function<void(const HxPtr&)>& fn) {
        if (!n) return;
        fn(n);
        walk(n->a, fn);
        walk(n->b, fn);
        walk(n->c, fn);
        for (const HxPtr& c : n->list) walk(c, fn);
        for (const HxStrPart& p : n->parts) walk(p.expr, fn);
        for (const HxCase& c : n->cases) {
            for (const HxPtr& v : c.values) walk(v, fn);
            walk(c.guard, fn);
            for (const HxPtr& b : c.body) walk(b, fn);
        }
        for (const HxCatch& c : n->catches) for (const HxPtr& b : c.body) walk(b, fn);
        for (const HxParam& p : n->params) walk(p.value, fn);
    }

    void walkMembers(const std::function<void(const HxPtr&)>& fn) {
        for (const HxMember& m : script_.members) {
            walk(m.value, fn);
            for (const HxPtr& s : m.body) walk(s, fn);
        }
        for (const HxPtr& s : script_.topLevel) walk(s, fn);
    }

    void readEventInfo() {
        for (const HxMember& m : script_.members) {
            if (m.name == "getTitle") {
                for (const HxPtr& s : m.body) {
                    if (s->k == HxK::Return && s->a && s->a->k == HxK::Str) title_ = s->a->s;
                }
            }
            if (m.name == "getEventSchema") {
                for (const HxPtr& s : m.body) {
                    walk(s, [&](const HxPtr& n) {
                        if (n->k != HxK::ObjLit) return;
                        std::string name;
                        std::string type;
                        for (size_t i = 0; i < n->keys.size(); i++) {
                            if (n->keys[i] == "name" && n->list[i]->k == HxK::Str) name = n->list[i]->s;
                            if (n->keys[i] == "type" && n->list[i]->k == HxK::Str) type = n->list[i]->s;
                        }
                        if (!name.empty()) {
                            schemaNames_.push_back(name);
                            schemaTypes_.push_back(type);
                        }
                    });
                }
            }
        }
        for (size_t i = 0; i < schemaNames_.size(); i++) valueIndex_[schemaNames_[i]] = static_cast<int>(i);
    }

    std::string missingClass(const std::string& rawName) const {
        std::string base = rawName.substr(0, rawName.find('<'));
        std::string name = lastSegment(base);
        if (name.empty() || !std::isupper(static_cast<unsigned char>(name[0]))) return "";
        if (name == className_ || name == "FullScreenScaleMode") return "";
        std::string path = base.find('.') == std::string::npos ? "" : base;
        if (path.empty()) {
            auto it = imports_.find(name);
            if (it != imports_.end()) path = it->second;
        }
        if (codename_ && (name == "FunkinSprite" || name == "FunkinText" || name == "FunkinShader" || name == "CustomShader")) return "";
        if (!path.empty()) return missingPath(path) ? name : "";
        if (kHaxeGlobals.count(name) || kHaxePaths.count(name)) return "";
        static const std::set<std::string> known = {"FunkinSprite", "FunkinSound", "FunkinText", "FlxAxes", "FlxTweenType", "CountdownStep", "Preferences",
            "Options", "VideoCutscene", "Save", "Constants", "MathUtil", "Vector", "AdjustColorShader", "FlxSkewedSprite", "CustomShader", "FunkinShader",
            "FlxTextBorderStyle", "FlxTextAlign", "FlxCameraFollowStyle", "BlendMode", "FlxKey", "FlxSave", "StringMap", "IntMap", "ObjectMap", "Function",
            "NewPaths", "AssetPaths", "Assets", "HapticUtil", "FunkinMemory", "CharacterType", "WindowUtil", "Bopper", "SongTimeScriptEvent"};
        if (known.count(name) || name.find("Event") != std::string::npos) return "";
        return name;
    }

    std::string missingRoot(const HxPtr& n) const {
        if (!n) return "";
        if (n->k == HxK::New) return missingClass(n->s);
        if (n->k == HxK::Ident) return missingClass(n->s);
        if (n->k == HxK::Cast || n->k == HxK::Paren || n->k == HxK::Field || n->k == HxK::Call || n->k == HxK::Index) return missingRoot(n->a);
        return "";
    }

    bool shaderName(const std::string& name) const {
        std::string n = lastSegment(name.substr(0, name.find('<')));
        return n == "AdjustColorShader" || n == "CustomShader" || n == "FunkinShader" || n == "FlxRuntimeShader" || n == "ErrorHandledRuntimeShader";
    }

    static bool typeIsSprite(const std::string& type) {
        std::string t = lastSegment(type.substr(0, type.find('<')));
        return t == "FlxSprite" || t == "FunkinSprite" || t == "FlxText" || t == "BGSprite" || t == "FlxAnimate" || t == "FunkinText" ||
               t == "FlxSkewedSprite" || t == "Bopper";
    }

    bool shaderFile(const HxPtr& n) const {
        return n && n->k == HxK::Call && n->a && n->a->k == HxK::Field && n->a->s == "fromFile" && n->a->a && n->a->a->k == HxK::Ident && shaderName(n->a->a->s) &&
               !n->list.empty();
    }

    static bool heldCall(const HxPtr& n) {
        static const std::set<std::string> kinds = {"FlxGraphic", "BitmapData", "FlxAtlasFrames", "FlxFlicker"};
        static const std::set<std::string> silent = {"stopFlickering", "isFlickering"};
        return n && n->k == HxK::Call && n->a && n->a->k == HxK::Field && n->a->a && n->a->a->k == HxK::Ident && kinds.count(n->a->a->s) && !silent.count(n->a->s);
    }

    bool isCreation(const HxPtr& n) {
        if (!n) return false;
        if (heldCall(n)) return true;
        if (shaderFile(n)) return true;
        if (n->k == HxK::Paren) return isCreation(n->a);
        if (n->k == HxK::New) {
            std::string t = lastSegment(n->s);
            if (t == "FlxSprite" || t == "FunkinSprite" || t == "FlxText" || t == "FlxSkewedSprite" || t == "BGSprite") return true;
            return !kPlainNew.count(t) && missingClass(n->s).empty();
        }
        if (n->k == HxK::Call && n->a && n->a->k == HxK::Field) {
            const HxPtr& callee = n->a;
            if (callee->a && callee->a->k == HxK::Ident && callee->a->s == "FunkinSprite") return true;
            static const std::set<std::string> fluent = {"loadGraphic", "makeGraphic", "screenCenter", "loadFrames", "makeSolidColor", "loadSparrow",
                "loadTexture", "loadTextureAtlas", "loadPacker", "loadSprite", "makeSolid"};
            if (isLoadedSound(n)) return true;
            if (fluent.count(callee->s)) return isCreation(callee->a);
        }
        return false;
    }

    bool isLoadedSound(const HxPtr& n) const {
        if (!n || n->k != HxK::Call || !n->a || n->a->k != HxK::Field) return false;
        const HxPtr& callee = n->a;
        bool loader = callee->s == "load" || callee->s == "loadSound";
        if (!loader || !callee->a) return false;
        if (callee->a->k == HxK::Ident && callee->a->s == "FunkinSound") return true;
        return callee->a->k == HxK::Field && callee->a->s == "sound" && callee->a->a && callee->a->a->k == HxK::Ident && callee->a->a->s == "FlxG";
    }

    bool heldCreation(const HxPtr& n) const {
        if (!n) return false;
        if (n->k == HxK::Paren) return heldCreation(n->a);
        if (shaderFile(n) || heldCall(n)) return true;
        if (isLoadedSound(n)) return true;
        if (n->k == HxK::Call && n->a && n->a->k == HxK::Field) return heldCreation(n->a->a);
        if (n->k != HxK::New) return false;
        std::string t = lastSegment(n->s);
        return t != "FlxSprite" && t != "FunkinSprite" && t != "FlxText" && t != "FlxSkewedSprite" && t != "BGSprite" && t != "FunkinText";
    }

    static bool givesCharacter(const HxPtr& n) {
        if (n->k != HxK::Call || !n->a || (n->a->k != HxK::Field && n->a->k != HxK::Ident)) return false;
        static const std::set<std::string> names = {"getBoyfriend", "getDad", "getGirlfriend", "getNamedProp"};
        return names.count(n->a->s) > 0;
    }

    static std::string assignedName(const HxPtr& t) {
        if (t->k == HxK::Ident) return t->s;
        if (t->k == HxK::Field && t->a && t->a->k == HxK::This) return t->s;
        return "";
    }

    void findSprites(const std::vector<HxPtr>& code) {
        for (const HxPtr& root : code) walk(root, [&](const HxPtr& n) {
            if (n->k == HxK::Field && n->a && n->a->k == HxK::Ident && kSpriteMembers.count(n->s)) spriteNames_.insert(n->a->s);
            if (n->k == HxK::Call && n->a && n->a->k == HxK::Field && n->a->a && n->a->a->k == HxK::Ident && !n->list.empty() && n->list[0]->k == HxK::Ident) {
                const std::string& owner = n->a->a->s;
                const std::string& name = n->a->s;
                if (owner == "FlxTween" && (name == "tween" || name == "cancelTweensOf" || name == "angle")) spriteNames_.insert(n->list[0]->s);
                if (owner == "FlxTween" && name == "color" && n->list.size() > 3) spriteNames_.insert(n->list[0]->s);
            }
            if (n->k == HxK::Call && n->a && n->a->k == HxK::Ident && n->a->s == "add" && !n->list.empty() && n->list[0]->k == HxK::Ident)
                spriteNames_.insert(n->list[0]->s);
        });
    }

    bool looksSprite(const std::string& name, const std::string& type) const {
        if (!type.empty() && type != "Dynamic" && type != "Null<Dynamic>") return typeIsSprite(type) || typeIsHeld(type);
        return spriteNames_.count(name) > 0;
    }

    static bool typeIsHeld(const std::string& type) {
        std::string t = lastSegment(type.substr(0, type.find('<')));
        if (t == "Null" && type.find('<') != std::string::npos) return typeIsSprite(type.substr(type.find('<') + 1, type.size() - type.find('<') - 2));
        return t == "BaseCharacter" || t == "Character" || t == "FlxObject" || t == "FlxBasic" || t == "FlxCamera" || t == "FlxBackdrop" || t == "StageProp" ||
               t == "FunkinBackdrop" || t == "FlxSpriteGroup" || t == "FlxTypedSpriteGroup" || t == "FlxGroup" || t == "FlxTypedGroup" || t == "FunkinCamera";
    }

    void prepass() {
        for (const HxMember& m : script_.members) if (m.isFunction) findSprites(m.body);
        findSprites(script_.topLevel);
        std::map<std::string, std::vector<HxPtr>> assigned;
        walkMembers([&](const HxPtr& n) {
            if (n->k == HxK::Assign && n->s == "=") {
                std::string name = assignedName(n->a);
                if (!name.empty()) assigned[name].push_back(n->b);
            }
        });
        std::set<std::string> known;
        for (const HxMember& m : script_.members) {
            known.insert(m.name);
            for (const HxParam& q : m.params) known.insert(q.name);
        }
        walkMembers([&](const HxPtr& n) {
            if (n->k == HxK::Var || n->k == HxK::For) for (const std::string& name : n->names) known.insert(name);
            for (const HxParam& q : n->params) known.insert(q.name);
        });
        if (kind_ != "character") {
            for (const auto& a : assigned) {
                if (known.count(a.first)) continue;
                bool made = false;
                for (const HxPtr& v : a.second) if (isCreation(v) || (v->k == HxK::Assign && isCreation(v->b))) made = true;
                if (!made) continue;
                HxMember m;
                m.name = a.first;
                script_.members.push_back(m);
            }
        }
        std::set<std::string> looped;
        walkMembers([&](const HxPtr& n) {
            if (n->k != HxK::For && n->k != HxK::While && n->k != HxK::DoWhile) return;
            walk(n, [&](const HxPtr& x) {
                if (x->k == HxK::Assign && x->s == "=" && isCreation(x->b)) looped.insert(assignedName(x->a));
            });
        });
        std::map<std::string, int> plainAssign;
        walkMembers([&](const HxPtr& n) {
            if (n->k == HxK::Assign && n->s == "=") {
                const HxPtr& t = n->a;
                std::string name;
                if (t->k == HxK::Ident) name = t->s;
                if (t->k == HxK::Field && t->a && t->a->k == HxK::This) name = t->s;
                if (!name.empty() && !isCreation(n->b)) plainAssign[name]++;
            }
        });
        for (const HxMember& m : script_.members) {
            if (m.isFunction) {
                methods_[m.name] = kPsychApi.count(m.name) || kLuaKeywords.count(m.name) ? "hx_" + m.name : m.name;
                bool gives = typeIsSprite(m.type) || typeIsHeld(m.type);
                std::set<std::string> made;
                for (const HxPtr& s : m.body) walk(s, [&](const HxPtr& n) {
                    if (n->k == HxK::Var) for (size_t i = 0; i < n->names.size(); i++) if (isCreation(n->list[i])) made.insert(n->names[i]);
                    if (n->k == HxK::Return && n->a && m.type.empty() && (isCreation(n->a) || givesCharacter(n->a) || (n->a->k == HxK::Ident && made.count(n->a->s)))) gives = true;
                });
                if (gives) spriteMethods_.insert(m.name);
                continue;
            }
            Sym s;
            if (codename_ && !script_.hasClass && !self() && m.value && m.value->k == HxK::This) {
                s.bound = std::make_shared<Val>(gameRoot());
                fields_[m.name] = s;
                continue;
            }
            s.lua = safe(m.name);
            if (kPsychApi.count(s.lua)) s.lua = "hx_" + s.lua;
            std::vector<HxPtr> values = assigned[m.name];
            if (m.value) values.push_back(m.value);
            std::string gone = missingClass(m.type);
            bool creates = false;
            bool real = false;
            bool held = false;
            bool shader = shaderName(m.type);
            for (const HxPtr& v : values) {
                if (v->k == HxK::Null) continue;
                std::string lost = missingRoot(v);
                if (!lost.empty()) {
                    gone = lost;
                    continue;
                }
                if ((v->k == HxK::New && shaderName(v->s)) || shaderFile(v)) shader = true;
                real = true;
                if (isCreation(v)) creates = true;
                if (heldCreation(v)) held = true;
            }
            creations_[m.name] = static_cast<int>(values.size());
            if (!gone.empty() && !real && !m.isStatic) {
                s.dead = gone;
                fields_[m.name] = s;
                fieldOrder_.push_back(m.name);
                continue;
            }
            bool sprite = typeIsSprite(m.type) || creates || shader || (typeIsHeld(m.type) && held);
            if (sprite) {
                s.hx = held || shader;
                s.shader = shader;
                s.spr = true;
                s.text = lastSegment(m.type) == "FlxText" || (m.value && m.value->k == HxK::New && lastSegment(m.value->s) == "FlxText");
                if (plainAssign.count(m.name) || looped.count(m.name) || (values.empty() && !shader)) {
                    varModeFields_.insert(m.name);
                    s.lit = false;
                } else {
                    s.lit = true;
                    s.lua = luaStr(m.name);
                    usedTags_.insert(m.name);
                }
            }
            applyType(s, m.type, m.value);
            fields_[m.name] = s;
            fieldOrder_.push_back(m.name);
        }
        std::set<std::string> spriteLocals;
        std::map<std::string, std::string> kinds;
        auto kindOf = [](const HxPtr& start) {
            HxPtr v = start;
            while (v && v->k == HxK::Call && v->a && v->a->k == HxK::Field && v->a->s == "start") v = v->a->a;
            if (v && v->k == HxK::New && lastSegment(v->s) == "FlxTimer") return std::string("timer");
            if (v && v->k == HxK::Call && v->a && v->a->k == HxK::Field && v->a->a && v->a->a->k == HxK::Ident && v->a->a->s == "FlxTween") return std::string("tween");
            return std::string();
        };
        walkMembers([&](const HxPtr& n) {
            if (n->k != HxK::Var) return;
            for (size_t i = 0; i < n->names.size(); i++) if (n->list[i] && !kindOf(n->list[i]).empty()) kinds[n->names[i]] = kindOf(n->list[i]);
        });
        walkMembers([&](const HxPtr& n) {
            if (n->k == HxK::Var) {
                for (size_t i = 0; i < n->names.size(); i++) if (isCreation(n->list[i]) || typeIsSprite(n->keys[i])) spriteLocals.insert(n->names[i]);
            }
        });
        walkMembers([&](const HxPtr& n) {
            if (n->k == HxK::Call && n->a && n->a->k == HxK::Field && n->a->s == "push" && n->a->a && n->a->a->k == HxK::Ident && !n->list.empty()) {
                const HxPtr& arg = n->list[0];
                bool sprite = isCreation(arg);
                if (arg->k == HxK::Ident) {
                    auto f = fields_.find(arg->s);
                    if (f != fields_.end() && f->second.spr) sprite = true;
                    if (spriteLocals.count(arg->s)) sprite = true;
                }
                auto f = fields_.find(n->a->a->s);
                std::string kind = kindOf(arg);
                if (arg->k == HxK::Ident && kinds.count(arg->s)) kind = kinds[arg->s];
                if (!kind.empty() && f != fields_.end()) f->second.elem = kind;
                if (sprite && f != fields_.end()) {
                    f->second.sprArr = true;
                    f->second.arr = true;
                }
            }
        });
    }

    static std::string defaultOf(const std::string& type) {
        if (type == "Int" || type == "Float") return "0";
        return type == "Bool" ? "false" : "";
    }

    void applyType(Sym& s, const std::string& type, const HxPtr& value) {
        std::string base = lastSegment(type.substr(0, type.find('<')));
        if (base == "Int" || base == "Float") s.num = true;
        if (value && (value->k == HxK::Int || value->k == HxK::Float) && (type.empty() || s.num)) s.num = true;
        if (base == "String") s.str = true;
        if (base == "Array") {
            s.arr = true;
            size_t lt = type.find('<');
            if (lt != std::string::npos && typeIsSprite(type.substr(lt + 1))) s.sprArr = true;
            if (lt != std::string::npos) {
                std::string item = lastSegment(type.substr(lt + 1, type.size() - lt - 2));
                if (item == "String") s.elem = "str";
                if (item == "Int" || item == "Float") s.elem = "num";
                if (item == "FlxTimer") s.elem = "timer";
                if (item == "FlxTween") s.elem = "tween";
                if (item == "FlxSound" || item == "FunkinSound") s.sprArr = true;
            }
        }
        if (base == "Map" || base == "StringMap" || base == "IntMap" || base == "ObjectMap") s.map = true;
        if (base == "FlxTween") s.kind = "tween";
        if (base == "FlxTimer") s.kind = "timer";
        if (base == "FlxSound" || base == "FunkinSound") s.kind = "sound";
        if (value) {
            if (value->k == HxK::Str) s.str = true;
            if (value->k == HxK::ArrayLit) {
                s.arr = true;
                bool words = !value->list.empty();
                bool numbers = words;
                for (const HxPtr& item : value->list) {
                    if (item->k != HxK::Str) words = false;
                    if (item->k != HxK::Int && item->k != HxK::Float) numbers = false;
                }
                if (s.elem.empty() && (words || numbers)) s.elem = words ? "str" : "num";
            }
            if (value->k == HxK::MapLit) s.map = true;
            if (value->k == HxK::New && (lastSegment(value->s) == "Map" || lastSegment(value->s) == "StringMap" || lastSegment(value->s) == "IntMap")) s.map = true;
        }
    }

    Sym* findSym(const std::string& name) {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            auto f = it->find(name);
            if (f != it->end()) return &f->second;
        }
        return nullptr;
    }

    Sym& declare(const std::string& name) {
        Sym& s = scopes_.back()[name];
        s = Sym();
        s.lua = safe(name);
        if (kPsychApi.count(s.lua)) s.lua = "hx_" + s.lua;
        return s;
    }

    std::string deadText(const std::string& what) const { return what + " doesn't exist in Psych"; }

    void noteDead(const std::string& what) {
        if (!deadUses_.count(what)) deadWhy_[what] = std::to_string(currentLine_);
        deadUses_[what]++;
    }

    static Val deadVal(const std::string& what) {
        Val v = lua("nil");
        v.dead = what;
        return v;
    }

    void pushScope() { scopes_.emplace_back(); }
    void popScope() { scopes_.pop_back(); }

    std::string useHelper(const std::string& name) {
        helpers_.insert(name);
        if (name == "hx_contains" || name == "hx_lastIndexOf") helpers_.insert("hx_indexOf");
        if (name == "hx_parseInt") helpers_.insert("hx_int");
        return name;
    }

    std::string uidTag(const std::string& base) {
        useHelper("hx_uid");
        return luaStr(base) + " .. hx_uid()";
    }

    std::string newTag(const std::string& prefix) {
        counter_++;
        std::string base = prefix + "_" + uniq_ + "_" + std::to_string(counter_);
        if (loopDepth_ > 0 || !inCreate_) return uidTag(base + "_");
        return luaStr(base);
    }

    void emitPre(const std::string& line) {
        if (pre_) pre_->push_back(line);
        else throw Unsupported{"this code has to run inside a function"};
    }

    std::string segsExpr(const std::vector<Seg>& segs, size_t from, bool stripDot) {
        std::vector<std::string> parts;
        std::string literal;
        bool haveLiteral = false;
        for (size_t i = from; i < segs.size(); i++) {
            std::string text = segs[i].text;
            if (i == from && stripDot && segs[i].lit && !text.empty() && text[0] == '.') text = text.substr(1);
            if (segs[i].lit) {
                literal += text;
                haveLiteral = true;
            } else {
                if (haveLiteral) parts.push_back(luaStr(literal));
                literal.clear();
                haveLiteral = false;
                parts.push_back(text);
            }
        }
        if (haveLiteral) parts.push_back(luaStr(literal));
        if (parts.empty()) return "''";
        std::string out;
        for (size_t i = 0; i < parts.size(); i++) {
            if (i) out += " .. ";
            out += parts[i];
        }
        return out;
    }

    std::string pathExpr(const Val& v) { return segsExpr(v.segs, 0, v.k != VK::Obj); }

    std::string tagExpr(const Val& v) { return segsExpr(v.segs, 0, false).substr(0); }

    std::string joinPath(const Val& v, const std::string& suffix) {
        std::vector<Seg> segs = v.segs;
        segs.push_back({true, suffix});
        return segsExpr(segs, 0, false);
    }

    std::string tagOf(const Val& v) {
        if (v.k == VK::Obj && !v.segs.empty()) {
            Val t = v;
            t.segs.resize(1);
            return segsExpr(t.segs, 0, false);
        }
        if (v.k == VK::Lua && v.spr) return v.lua;
        throw Unsupported{"this value is not a sprite made by the script"};
    }

    bool subIs(const Val& v, const std::string& sub) {
        std::string joined;
        for (size_t i = 1; i < v.segs.size(); i++) {
            if (!v.segs[i].lit) return false;
            joined += v.segs[i].text;
        }
        return joined == sub;
    }

    std::string literalTag(const Val& v) {
        if (v.k == VK::Obj && !v.segs.empty() && v.segs[0].lit) return v.segs[0].text;
        return "";
    }

    Val asObj(const Val& v) {
        if (v.k == VK::Obj) return v;
        if (v.k == VK::Lua && v.spr) {
            Val o = objExpr(v.lua);
            o.text = v.text;
            o.hx = v.hx;
            o.shader = v.shader;
            return o;
        }
        return v;
    }

    std::string rd(const Val& v, int prec = 0) {
        std::string s;
        int p = P_ATOM;
        switch (v.k) {
            case VK::Lua:
                if (!v.dead.empty()) throw Dropped{v.dead};
                if (v.none) throw Unsupported{"this call has no value"};
                s = v.lua;
                p = v.prec;
                break;
            case VK::Obj:
                if (v.segs.size() == 1) s = tagExpr(v);
                else if (v.segs.size() == 2 && v.segs[1].lit && v.segs[1].text == ".shader" && !nullCheck_) s = pathExpr(v);
                else s = "getProperty(" + pathExpr(v) + ")";
                break;
            case VK::Game:
                if (v.segs.empty()) throw Unsupported{"PlayState itself can't be passed around in Lua"};
                s = "getProperty(" + pathExpr(v) + ")";
                break;
            case VK::Cls:
                if (v.segs.empty()) throw Unsupported{"class " + v.cls + " can't be used as a value in Lua"};
                s = "getPropertyFromClass(" + luaStr(v.cls) + ", " + pathExpr(v) + ")";
                break;
            case VK::Ns:
                throw Unsupported{v.cls + " can't be used as a value in Lua"};
            case VK::Event:
                if (v.path.empty()) throw Dropped{"the event object"};
                return eventRead(v, prec);
            case VK::Stage:
                throw Unsupported{"the stage itself can't be used as a value in Lua"};
        }
        return p < prec ? "(" + s + ")" : s;
    }

    std::string L(const HxPtr& n, int prec = 0) { return rd(ev(n), prec); }

    std::string prefix(const Val& v) {
        std::string s = rd(v, P_ATOM);
        if (!s.empty() && (s[0] == '\'' || s[0] == '"' || s[0] == '{' || s.compare(0, 8, "function") == 0)) return "(" + s + ")";
        return s;
    }

    struct EventTree {
        std::map<std::string, EventTree> nodes;
        std::string value;
    };

    static std::string eventPath(const HxPtr& n, const std::string& param) {
        if (n->k == HxK::Call) {
            std::string inner = n->a && n->a->k == HxK::Field && n->list.empty() ? eventPath(n->a, param) : "";
            return inner.empty() ? "" : inner + "()";
        }
        if (n->k != HxK::Field || !n->a) return "";
        if (n->a->k == HxK::Ident && n->a->s == param) return n->s;
        std::string inner = eventPath(n->a, param);
        return inner.empty() ? "" : inner + "." + n->s;
    }

    static std::string eventTable(const EventTree& tree) {
        std::string out;
        for (const auto& node : tree.nodes) {
            std::string key = node.first;
            bool method = key.size() > 2 && key.compare(key.size() - 2, 2, "()") == 0;
            if (method) key.resize(key.size() - 2);
            if (!isIdent(key) || kLuaKeywords.count(key)) continue;
            std::string value = node.second.nodes.empty() ? node.second.value : eventTable(node.second);
            if (value.empty()) continue;
            out += (out.empty() ? "" : ", ") + key + " = " + (method ? "function() return " + value + " end" : value);
        }
        return "{" + out + "}";
    }

    void eventPaths(const std::string& name, size_t index, std::set<std::string>& paths, std::set<std::string>& seen) {
        if (!seen.insert(name + "#" + std::to_string(index)).second) return;
        for (const HxMember& m : script_.members) {
            if (!m.isFunction || m.name != name || index >= m.params.size()) continue;
            const std::string& param = m.params[index].name;
            for (const HxPtr& root : m.body) walk(root, [&](const HxPtr& n) {
                std::string path = eventPath(n, param);
                if (!path.empty()) paths.insert(path);
                if (n->k == HxK::Call && n->a && n->a->k == HxK::Ident) {
                    for (size_t i = 0; i < n->list.size(); i++) if (n->list[i]->k == HxK::Ident && n->list[i]->s == param) eventPaths(n->a->s, i, paths, seen);
                }
            });
        }
    }

    std::string eventArg(const std::string& method, size_t index) {
        std::set<std::string> paths;
        std::set<std::string> seen;
        eventPaths(method, index, paths, seen);
        EventTree tree;
        for (const std::string& path : paths) {
            Val v = eventVal();
            v.path = path;
            std::string value;
            try {
                value = eventRead(v, 0);
            } catch (const Dropped&) {
                continue;
            }
            EventTree* node = &tree;
            size_t start = 0;
            for (;;) {
                size_t dot = path.find('.', start);
                node = &node->nodes[path.substr(start, dot == std::string::npos ? std::string::npos : dot - start)];
                if (dot == std::string::npos) break;
                start = dot + 1;
            }
            node->value = value;
        }
        return eventTable(tree);
    }

    std::string methodArgs(const std::string& method, const std::vector<HxPtr>& args) {
        std::string out;
        for (size_t i = 0; i < args.size(); i++) {
            Val v = ev(args[i]);
            out += (i ? ", " : "") + (v.k == VK::Event && v.path.empty() ? eventArg(method, i) : rd(v));
        }
        return out;
    }

    std::string argList(const std::vector<HxPtr>& args, size_t from = 0) {
        std::string out;
        for (size_t i = from; i < args.size(); i++) {
            if (i > from) out += ", ";
            out += L(args[i]);
        }
        return out;
    }

    std::string arg(const std::vector<HxPtr>& args, size_t i, const std::string& fallback) { return i < args.size() ? L(args[i]) : fallback; }

    std::string colorHex(const HxPtr& n) {
        Val v = ev(n);
        if (!v.hex.empty()) return luaStr(v.hex);
        if (v.str) return rd(v);
        return useHelper("hx_hex") + "(" + rd(v) + ")";
    }

    std::string colorNumber(const HxPtr& n) {
        Val v = ev(n);
        if (!v.hex.empty()) return "getColorFromHex(" + luaStr(v.hex) + ")";
        if (v.str) return "getColorFromHex(" + rd(v) + ")";
        return rd(v);
    }

    std::string cameraName(const Val& v) {
        std::string t = literalTag(v);
        if (v.segs.size() != 1) return "";
        if (t == "camGame") return "game";
        if (t == "camHUD") return "hud";
        if (t == "camOther") return "other";
        return "";
    }

    Val eventVal() {
        Val v;
        v.k = VK::Event;
        return v;
    }

    static bool atomic(const std::string& code) {
        if (code.empty() || !(std::isalpha(static_cast<unsigned char>(code[0])) || code[0] == '_') || code.back() != ')') return false;
        size_t open = code.find('(');
        if (open == std::string::npos) return false;
        int depth = 0;
        for (size_t i = open; i < code.size(); i++) {
            char c = code[i];
            if (c == '\'' || c == '"') {
                char q = c;
                i++;
                while (i < code.size() && code[i] != q) i += code[i] == '\\' ? 2 : 1;
                continue;
            }
            if (c == '(') depth++;
            if (c == ')' && --depth == 0) return i + 1 == code.size();
        }
        return false;
    }

    std::string eventRead(const Val& v, int prec) {
        auto f = eventMap_.find(v.path);
        if (f != eventMap_.end()) {
            bool simple = f->second.find(' ') == std::string::npos || atomic(f->second);
            return simple || prec == 0 ? f->second : "(" + f->second + ")";
        }
        std::string path = v.path;
        std::string field;
        size_t dot = path.rfind('.');
        std::string head = dot == std::string::npos ? "" : path.substr(0, dot);
        field = dot == std::string::npos ? path : path.substr(dot + 1);
        if ((head == "eventData.value" || head == "value") && (eventKind_ == "event" || eventKind_ == "handle")) return valueRead(field, prec);
        if (eventKind_ == "note") {
            auto hit = hitFields().find(path);
            std::string note = hit != hitFields().end() ? hit->second : noteField(path);
            if (path == "healthChange" && eventCall_ == "noteMiss") return "-getPropertyFromGroup('notes', id, 'missHealth')";
            if (!note.empty()) return "getPropertyFromGroup('notes', id, " + luaStr(note) + ")";
        }
        if (path == "eventCanceled" || path == "cancelled" || path == "canceled") return "false";
        throw Dropped{"event." + v.path};
    }

    std::string valueRead(const std::string& field, int prec) {
        auto it = valueIndex_.find(field);
        int index;
        if (it == valueIndex_.end()) {
            index = static_cast<int>(valueIndex_.size());
            valueIndex_[field] = index;
        } else {
            index = it->second;
        }
        if (index > 1) {
            issue(0, "Psych events only have two values; \"" + field + "\" is nil.");
            return "nil";
        }
        std::string name = index == 0 ? "value1" : "value2";
        std::string type = static_cast<size_t>(index) < schemaTypes_.size() ? schemaTypes_[index] : "";
        if (type == "float" || type == "integer" || type == "number") return "tonumber(" + name + ")";
        if (type == "bool") return prec > P_CMP ? "(" + name + " == 'true')" : name + " == 'true'";
        return name;
    }

    Val ident(const std::string& name, int line) {
        if (Sym* s = findSym(name)) return symVal(*s);
        auto f = fields_.find(name);
        if (f != fields_.end()) return symVal(f->second);
        auto m = methods_.find(name);
        if (m != methods_.end()) return lua(m->second);
        return global(name, line);
    }

    Val symVal(const Sym& s) {
        if (!s.dead.empty()) return deadVal(s.dead);
        if (s.bound) return *s.bound;
        if (s.kind == "event") return eventVal();
        if (s.kind == "self") return objExpr("hx_self");
        if (s.kind == "timerParam" || s.kind == "tweenParam") {
            Val v = ns(s.kind);
            v.path = s.extra;
            v.lua = s.lua;
            return v;
        }
        if (s.spr) {
            if (s.lit) {
                Val v = objLit(s.lua.substr(1, s.lua.size() - 2));
                v.text = s.text;
                v.hx = s.hx;
                v.shader = s.shader;
                return v;
            }
            Val v = objExpr(s.lua);
            v.text = s.text;
            v.hx = s.hx;
            v.shader = s.shader;
            return v;
        }
        Val v = lua(s.lua);
        v.str = s.str;
        v.arr = s.arr;
        v.map = s.map;
        v.sprArr = s.sprArr;
        v.elem = s.elem;
        v.isNum = s.num;
        v.tagKind = s.kind;
        return v;
    }

    std::string importOf(const std::string& name) {
        auto it = imports_.find(name);
        return it == imports_.end() ? "" : it->second;
    }

    Val global(const std::string& name, int line) {
        static const std::set<std::string> namespaces = {"FlxG", "Paths", "Math", "Std", "StringTools", "FlxTween", "FlxEase", "FlxTimer", "FlxColor",
            "FlxMath", "FunkinSprite", "FlxSprite", "FlxText", "Highscore", "FunkinSound", "FlxSound", "FlxAxes", "FlxTweenType", "CountdownStep",
            "Reflect", "PlayState", "Conductor", "Preferences", "Options", "VideoCutscene", "Json", "Lambda", "Type", "FlxPoint", "Save",
            "FullScreenScaleMode", "Constants", "MathUtil", "CharacterType", "FlxTextBorderStyle", "FlxTextAlign", "BlendMode", "Assets", "WindowUtil"};
        static const std::set<std::string> roots = {"funkin", "flixel", "openfl", "lime", "haxe"};
        if (name == "__script__") return deadVal("the script object");
        if (name == "vcamPoint") return deadVal("vcamPoint");
        if (roots.count(name)) {
            Val v = ns("path");
            v.path = name;
            return v;
        }
        if (name == "Preferences" || name == "Options" || name == "ClientPrefs") return ns("prefs");
        if (namespaces.count(name)) return ns(name);
        if (name == "currentStage" && kind_ == "character") {
            Val v;
            v.k = VK::Stage;
            return v;
        }
        if (name == "controls") return ns("controls");
        if (codename_ && !self()) {
            Val adapted;
            if (name != "currentVariation" && adaptGame(name, adapted)) return adapted;
        }
        if (self() && codename_ && !name.empty() && std::islower(static_cast<unsigned char>(name[0]))) {
            static const std::set<std::string> outer = {"curBeat", "curStep", "curMeasure", "curSection", "curBeatFloat", "curStepFloat", "game", "SONG", "stage",
                "boyfriend", "dad", "gf", "girlfriend", "camGame", "camHUD", "downscroll", "isStoryMode"};
            if (!outer.count(name)) {
                usesSelf_ = true;
                return field(objExpr("hx_self"), name, line);
            }
        }
        if (codename_) {
            Val g = codenameGlobal(name);
            if (g.k != VK::Lua || !g.lua.empty()) return g;
        }
        if (kind_ == "stage" && (name == "camZoom" || name == "defaultCameraZoom")) return gameProp("defaultCamZoom");
        if (self() && !name.empty() && std::islower(static_cast<unsigned char>(name[0]))) {
            usesSelf_ = true;
            Val self = objExpr("hx_self");
            return field(self, name, line);
        }
        if (opt_.stageProps.count(name)) return objLit(name);
        std::string gone = missingClass(name);
        if (!gone.empty()) return deadVal(gone);
        std::string imp = importOf(name);
        if (!imp.empty()) {
            std::string alias = lastSegment(imp);
            if (alias != name && namespaces.count(alias)) return ns(alias);
            return clsVal(psychClass(imp));
        }
        auto known = kHaxePaths.find(name);
        if (known != kHaxePaths.end()) return clsVal(known->second);
        if (!name.empty() && std::isupper(static_cast<unsigned char>(name[0]))) throw Unsupported{"class " + name + " has no Lua equivalent"};
        if ((kind_ == "stage" || kind_ == "song" || kind_ == "module") && name == "instance") return gameRoot();
        if (name == "currentStage") {
            Val v;
            v.k = VK::Stage;
            return v;
        }
        issue(line, "\"" + name + "\" is not declared in this script; it is read as a Lua global.");
        return lua(safe(name));
    }

    static std::string psychClass(const std::string& path) {
        static const std::map<std::string, std::string> renames = {{"funkin.play.PlayState", "states.PlayState"},
            {"funkin.play.GameOverSubState", "substates.GameOverSubstate"}, {"funkin.game.GameOverSubstate", "substates.GameOverSubstate"},
            {"funkin.play.PauseSubState", "substates.PauseSubState"}, {"funkin.menus.PauseSubState", "substates.PauseSubState"}, {"funkin.Conductor", "backend.Conductor"},
            {"funkin.Paths", "backend.Paths"}, {"funkin.graphics.FunkinSprite", "flixel.FlxSprite"}, {"funkin.Preferences", "backend.ClientPrefs"},
            {"funkin.backend.system.Conductor", "backend.Conductor"}, {"funkin.game.PlayState", "states.PlayState"},
            {"funkin.assets.Paths", "backend.Paths"}, {"funkin.backend.assets.Paths", "backend.Paths"}, {"funkin.backend.utils.CoolUtil", "backend.CoolUtil"}};
        auto it = renames.find(path);
        if (it != renames.end()) return it->second;
        if (path.compare(0, 7, "funkin.") == 0) {
            auto known = kHaxePaths.find(lastSegment(path));
            if (known != kHaxePaths.end()) return known->second;
        }
        return path;
    }

    Val codenameGlobal(const std::string& name) {
        static const std::map<std::string, std::string> globals = {{"curBeat", "curBeat"}, {"curStep", "curStep"}, {"curMeasure", "curSection"},
            {"curSection", "curSection"}, {"downscroll", "downscroll"}, {"isStoryMode", "isStoryMode"}};
        auto g = globals.find(name);
        if (g != globals.end()) return numVal(g->second);
        if (name == "curBeatFloat") return numVal("getSongPosition() / crochet", P_MUL);
        if (name == "curStepFloat") return numVal("getSongPosition() / stepCrochet", P_MUL);
        if (name == "game") return gameRoot();
        if (name == "SONG") return ns("song");
        if (name == "stage") return ns("cnestage");
        static const std::set<std::string> gameNames = {"boyfriend", "dad", "gf", "girlfriend", "camGame", "camHUD", "camOther", "health", "misses",
            "combo", "songScore", "defaultCamZoom", "camZooming", "iconP1", "iconP2", "healthBar", "healthBarBG", "scoreTxt", "missesTxt",
            "accuracyTxt", "vocals", "inCutscene", "camFollow", "camZoomingInterval", "camZoomingStrength", "songLength", "accuracy",
            "maxHealth", "paused", "startingSong", "endingSong"};
        if (gameNames.count(name)) return gameField(gameRoot(), name);
        if (!name.empty() && std::islower(static_cast<unsigned char>(name[0])) && name != "trace") {
            issue(0, "\"" + name + "\" is read from PlayState with getProperty(); check it exists in Psych.");
            return gameProp(name);
        }
        return lua("");
    }

    Val gameField(const Val&, const std::string& name) {
        Val adapted;
        if (adaptGame(name, adapted)) return adapted;
        static const std::map<std::string, std::string> objects = {{"camGame", "camGame"}, {"camHUD", "camHUD"}, {"camCutscene", "camOther"},
            {"camOther", "camOther"}, {"iconP1", "iconP1"}, {"iconP2", "iconP2"}, {"healthBar", "healthBar"}, {"healthBarBG", "healthBar.bg"},
            {"scoreText", "scoreTxt"}, {"scoreTxt", "scoreTxt"}, {"timeBar", "timeBar"}, {"timeTxt", "timeTxt"}, {"botplayTxt", "botplayTxt"},
            {"vocals", "vocals"}, {"camFollow", "camFollow"}, {"cameraFollowPoint", "camFollow"}, {"boyfriend", "boyfriend"}, {"dad", "dad"},
            {"gf", "gf"}, {"girlfriend", "gf"}, {"missesTxt", "scoreTxt"}, {"accuracyTxt", "scoreTxt"}};
        static const std::map<std::string, std::string> props = {{"currentCameraZoom", "defaultCamZoom"}, {"defaultCameraZoom", "defaultCamZoom"},
            {"defaultCamZoom", "defaultCamZoom"}, {"stageZoom", "defaultCamZoom"}, {"health", "health"}, {"songScore", "songScore"},
            {"misses", "songMisses"}, {"songMisses", "songMisses"}, {"combo", "combo"}, {"camZooming", "camZooming"}, {"isInCutscene", "inCutscene"},
            {"inCutscene", "inCutscene"}, {"isBotPlayMode", "cpuControlled"}, {"cpuControlled", "cpuControlled"}, {"isGamePaused", "paused"},
            {"paused", "paused"}, {"startingSong", "startingSong"}, {"endingSong", "endingSong"}, {"songLength", "songLength"},
            {"maxHealth", "maxHealth"}, {"accuracy", "ratingPercent"}, {"camZoomingInterval", "camZoomingMult"}, {"camZoomingStrength", "camZoomingDecay"},
            {"cameraBopMultiplier", "camZoomingMult"}};
        if (name == "currentStage") {
            Val v;
            v.k = VK::Stage;
            return v;
        }
        if (name == "currentSong" || name == "SONG") return ns("song");
        if (name == "currentDifficulty") return strVal("difficultyName");
        if (name == "instance") return gameRoot();
        auto o = objects.find(name);
        if (o != objects.end()) return objLit(o->second);
        auto p = props.find(name);
        if (p != props.end()) {
            Val v = gameProp(p->second);
            return v;
        }
        return gameProp(name);
    }

    Val conductorField(const std::string& name) {
        if (name == "instance") return ns("conductor");
        if (name == "currentBeat" || name == "curBeat") return numVal("curBeat");
        if (name == "currentStep" || name == "curStep") return numVal("curStep");
        if (name == "currentMeasure" || name == "curMeasure" || name == "curSection") return numVal("curSection");
        if (name == "songPosition") return numVal("getSongPosition()");
        if (name == "bpm") return numVal("bpm");
        if (name == "beatLengthMs" || name == "crochet") return numVal("crochet");
        if (name == "stepLengthMs" || name == "stepCrochet") return numVal("stepCrochet");
        if (name == "currentBeatTime" || name == "curBeatFloat") return numVal("getSongPosition() / crochet", P_MUL);
        if (name == "currentStepTime" || name == "curStepFloat") return numVal("getSongPosition() / stepCrochet", P_MUL);
        if (name == "currentMeasureTime" || name == "curMeasureFloat") return numVal("getSongPosition() / (crochet * 4)", P_MUL);
        Val v = clsVal("backend.Conductor");
        v.segs.push_back({true, "." + name});
        return v;
    }

    static Val constant(const std::string& name) {
        static const std::map<std::string, double> numbers = {{"PIXEL_ART_SCALE", 6}, {"HEALTH_MAX", 2}, {"HEALTH_MIN", 0}, {"HEALTH_STARTING", 1},
            {"MS_PER_SEC", 1000}, {"SECS_PER_MIN", 60}, {"STEPS_PER_BEAT", 4}, {"DEFAULT_BOP_INTENSITY", 1.015}, {"DEFAULT_ZOOM_RATE", 4},
            {"DEFAULT_ZOOM_OFFSET", 0}, {"DEFAULT_BPM", 100}, {"DEFAULT_SCROLLSPEED", 1}, {"PIXELS_PER_MS", 0.45}, {"HIT_WINDOW_MS", 160},
            {"COUNTDOWN_VOLUME", 0.6}, {"STRUMLINE_X_OFFSET", 48}, {"STRUMLINE_Y_OFFSET", 24}, {"DEFAULT_CAMERA_FOLLOW_RATE", 0.04},
            {"GHOST_TAP_DELAY", 0.375}, {"HEALTH_MISS_PENALTY", -0.08}, {"HEALTH_GHOST_MISS_PENALTY", -0.08}, {"DEFAULT_TIME_SIGNATURE_NUM", 4},
            {"DEFAULT_TIME_SIGNATURE_DEN", 4}, {"DEFAULT_PROP_RATE", 1}, {"MIN_PER_HOUR", 60}, {"SECS_PER_HOUR", 3600}, {"US_PER_MS", 1000}};
        static const std::map<std::string, std::string> texts = {{"DEFAULT_DIFFICULTY", "normal"}, {"DEFAULT_CHARACTER", "bf"}, {"DEFAULT_VARIATION", "default"},
            {"DEFAULT_STAGE", "mainStage"}, {"DEFAULT_NOTE_STYLE", "funkin"}, {"DEFAULT_PIXEL_NOTE_STYLE", "pixel"}, {"DEFAULT_HEALTH_ICON", "face"},
            {"DEFAULT_SONG", "tutorial"}, {"DEFAULT_LEVEL", "tutorial"}, {"ANIMATION_HOLD_SUFFIX", "-hold"}, {"ANIMATION_END_SUFFIX", "-end"},
            {"EXT_SOUND", "ogg"}, {"EXT_VIDEO", "mp4"}, {"EXT_IMAGE", "png"}, {"EXT_DATA", "json"}};
        auto n = numbers.find(name);
        if (n != numbers.end()) return numVal(numText(n->second), n->second < 0 ? P_UN : P_ATOM);
        auto t = texts.find(name);
        if (t != texts.end()) return strVal(luaStr(t->second));
        if (name == "CENSOR_EXPLETIVES") return lua("false");
        Val list;
        if (name == "DEFAULT_DIFFICULTY_LIST") list = lua("{'easy', 'normal', 'hard'}");
        else if (name == "DEFAULT_DIFFICULTY_LIST_ERECT") list = lua("{'erect', 'nightmare'}");
        else if (name == "DEFAULT_DIFFICULTY_LIST_FULL") list = lua("{'easy', 'normal', 'hard', 'erect', 'nightmare'}");
        else if (name == "DEFAULT_VARIATION_LIST") list = lua("{'default', 'erect', 'pico', 'bf'}");
        else return deadVal("Constants." + name);
        list.arr = true;
        return list;
    }

    static std::string lowerText(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    Val nsField(const Val& base, const std::string& name, int line) {
        if (base.cls == "zero") return numVal("0");
        if (base.cls == "one") return numVal("1");
        if (base.cls == "FullScreenScaleMode") return ns(name.find("cale") != std::string::npos ? "one" : "zero");
        if (base.cls == "controls") return controlField(name);
        if (base.cls.compare(0, 10, "strumline:") == 0) return strumlineField(base.cls.substr(10), name);
        if (base.cls.compare(0, 6, "atlas:") == 0) {
            if (name == "frameRate") return numVal("getProperty(" + luaStr(base.cls.substr(6) + ".anim.framerate") + ")");
            return deadVal("sprite.library");
        }
        if (base.cls == "cnestage" && (name == "stageName" || name == "stageFile")) return strVal("curStage");
        const std::string& n = base.cls;
        if (n == "path") {
            std::string path = base.path + "." + name;
            if (!std::isupper(static_cast<unsigned char>(name[0]))) {
                Val v = ns("path");
                v.path = path;
                return v;
            }
            if (missingPath(path)) return deadVal(name);
            imports_[name] = path;
            return global(name, line);
        }
        if (n == "Constants") return constant(name);
        if (n == "FlxTextBorderStyle" || n == "FlxTextAlign" || n == "BlendMode") return strVal(luaStr(lowerText(name)));
        if (n == "CharacterType") return strVal(luaStr(name));
        if (n == "Save") return deadVal("Save");
        if (n == "PlayState") {
            if (name == "instance") return gameRoot();
            if (name == "SONG") return ns("song");
            if (name == "isStoryMode") return lua("isStoryMode");
            if (name == "storyDifficulty") return numVal("difficulty");
            if (name == "seenCutscene") return lua("seenCutscene");
            Val v = clsVal("states.PlayState");
            v.segs.push_back({true, "." + name});
            return v;
        }
        if (n == "conductor" || n == "Conductor") return conductorField(name);
        if (n == "FlxG") {
            if (name == "camera") return objLit("camGame");
            if (name == "width") return numVal("screenWidth");
            if (name == "height") return numVal("screenHeight");
            if (name == "random" || name == "keys" || name == "mouse" || name == "sound") return ns(name);
            Val v = clsVal("flixel.FlxG");
            v.segs.push_back({true, "." + name});
            return v;
        }
        if (n == "keys") {
            if (name == "justPressed") return ns("keys:keyboardJustPressed");
            if (name == "pressed") return ns("keys:keyboardPressed");
            if (name == "justReleased") return ns("keys:keyboardReleased");
            throw Unsupported{"FlxG.keys." + name + " has no Lua equivalent"};
        }
        if (n.compare(0, 5, "keys:") == 0) return callVal(n.substr(5) + "(" + luaStr(name) + ")");
        if (n == "mouse") {
            if (name == "justPressed") return callVal("mouseClicked('left')");
            if (name == "pressed") return callVal("mousePressed('left')");
            if (name == "justReleased") return callVal("mouseReleased('left')");
            if (name == "justPressedRight") return callVal("mouseClicked('right')");
            if (name == "pressedRight") return callVal("mousePressed('right')");
            if (name == "x" || name == "screenX") return numVal("getMouseX('game')");
            if (name == "y" || name == "screenY") return numVal("getMouseY('game')");
            Val v = clsVal("flixel.FlxG");
            v.segs.push_back({true, ".mouse." + name});
            return v;
        }
        if (n == "sound") {
            Val v = clsVal("flixel.FlxG");
            v.segs.push_back({true, ".sound." + name});
            return v;
        }
        if (n == "Math") {
            if (name == "PI") return numVal("math.pi");
            if (name == "POSITIVE_INFINITY") return numVal("math.huge");
            if (name == "NEGATIVE_INFINITY") return numVal("-math.huge", P_UN);
            if (name == "NaN") return numVal("(0 / 0)");
            throw Unsupported{"Math." + name + " has no Lua equivalent"};
        }
        if (n == "FlxColor") return colorConst(name);
        if (n == "FlxEase") return strVal(luaStr(name));
        if (n == "FlxTweenType") {
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return strVal(luaStr(lower));
        }
        if (n == "FlxAxes") {
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return strVal(luaStr(lower));
        }
        if (n == "CountdownStep") {
            static const std::map<std::string, int> steps = {{"BEFORE", -1}, {"THREE", 0}, {"TWO", 1}, {"ONE", 2}, {"GO", 3}, {"AFTER", 4}};
            auto it = steps.find(name);
            if (it != steps.end()) return numVal(std::to_string(it->second));
        }
        if (n == "prefs") return prefsField(name);
        if (n == "Highscore") {
            if (name == "tallies") return ns("tallies");
            throw Unsupported{"Highscore." + name + " has no Lua equivalent"};
        }
        if (n == "tallies") {
            if (name == "sick" || name == "good" || name == "bad" || name == "shit") {
                static const std::map<std::string, std::string> order = {{"sick", "0"}, {"good", "1"}, {"bad", "2"}, {"shit", "3"}};
                return numVal("getPropertyFromGroup('ratingsData', " + order.at(name) + ", 'hits')");
            }
            if (name == "missed") return numVal("getProperty('songMisses')");
            if (name == "combo") return numVal("getProperty('combo')");
            if (name == "totalNotesHit") return numVal("getProperty('songHits')");
            throw Unsupported{"Highscore.tallies." + name + " has no Lua equivalent"};
        }
        if (n == "song") {
            if (name == "id" || name == "songId" || name == "song") return strVal("songPath");
            if (name == "songName" || name == "name" || name == "title" || name == "displayName") return strVal("songName");
            if (name == "meta") return ns("song");
            if (name == "bpm") return numVal("bpm");
            if (name == "stage") return strVal("curStage");
            static const std::set<std::string> kept = {"speed", "player1", "player2", "gfVersion", "needsVoices", "arrowSkin", "splashSkin"};
            if (!kept.count(name)) return deadVal("song." + name);
            Val v = clsVal("states.PlayState");
            v.segs.push_back({true, ".SONG." + name});
            return v;
        }
        if (n == "timerParam") {
            size_t a = base.path.find('|');
            size_t b = base.path.find('|', a + 1);
            std::string tag = base.path.substr(0, a);
            std::string loops = base.path.substr(a + 1, b - a - 1);
            std::string left = base.path.substr(b + 1);
            if (name == "loopsLeft") return numVal(left);
            if (name == "elapsedLoops") return numVal(loops + " - " + left, P_ADD);
            if (name == "finished") return lua(left + " == 0", P_CMP);
            if (name == "loops") return numVal(loops);
            throw Unsupported{"timer." + name + " has no Lua equivalent"};
        }
        if (n == "tweenParam") {
            if (name == "percent" || name == "scale" || name == "duration" || name == "executions") return numVal("getProperty(" + base.lua + " .. " + luaStr("." + name) + ")");
            if (name == "finished" || name == "active" || name == "backward") return lua("getProperty(" + base.lua + " .. " + luaStr("." + name) + ")");
            throw Unsupported{"tween." + name + " has no Lua equivalent"};
        }
        (void)line;
        throw Unsupported{n + "." + name + " has no Lua equivalent"};
    }

    Val prefsField(const std::string& name) {
        static const std::map<std::string, std::string> globals = {{"downscroll", "downscroll"}, {"downScroll", "downscroll"},
            {"middlescroll", "middlescroll"}, {"middleScroll", "middlescroll"}, {"flashingLights", "flashingLights"}, {"flashing", "flashingLights"},
            {"lowQuality", "lowQuality"}, {"ghostTapping", "ghostTapping"}, {"zoomCamera", "cameraZoomOnBeat"}, {"camZoomOnBeat", "cameraZoomOnBeat"},
            {"shaders", "shadersEnabled"}, {"gameplayShaders", "shadersEnabled"}, {"lowMemoryMode", "lowQuality"}, {"hideHud", "hideHud"}, {"framerate", "framerate"}, {"noteOffset", "noteOffset"}};
        auto it = globals.find(name);
        if (it != globals.end()) return lua(it->second);
        if (name == "naughtyness") return lua("true");
        if (name == "week6PixelPerfect" || name == "subtitles") return lua("false");
        Val v = clsVal("backend.ClientPrefs");
        v.segs.push_back({true, ".data." + name});
        return v;
    }

    Val colorConst(const std::string& name) {
        static const std::map<std::string, std::string> colors = {{"WHITE", "FFFFFF"}, {"BLACK", "000000"}, {"RED", "FF0000"}, {"GREEN", "008000"},
            {"LIME", "00FF00"}, {"BLUE", "0000FF"}, {"YELLOW", "FFFF00"}, {"ORANGE", "FFA500"}, {"PURPLE", "800080"}, {"PINK", "FFC0CB"},
            {"MAGENTA", "FF00FF"}, {"CYAN", "00FFFF"}, {"GRAY", "808080"}, {"BROWN", "8B4513"}, {"TRANSPARENT", "000000"}};
        auto it = colors.find(name);
        if (it == colors.end()) throw Unsupported{"FlxColor." + name + " has no Lua equivalent"};
        Val v = numVal("getColorFromHex(" + luaStr(it->second) + ")");
        v.hex = it->second;
        return v;
    }

    static Val readonly(const std::string& name, Val v) {
        v.path = "readonly:" + name;
        return v;
    }

    std::string layerKey(const Val& owner) {
        std::string lit = literalTag(owner);
        if (lit == "boyfriend" || lit == "dad" || lit == "gf") return luaStr(lit + "Group");
        if (!owner.segs[0].lit && owner.segs[0].text == "hx_self") return "hx_self .. 'Group'";
        return tagExpr(owner);
    }

    bool adaptObj(const Val& base, const std::string& name, Val& out) {
        if (base.segs.size() != 1 || base.shader) return false;
        std::string tag = tagExpr(base);
        std::string lit = literalTag(base);
        bool own = !base.segs[0].lit && base.segs[0].text == "hx_self";
        if (name == "debug" && own) out = lua("false");
        else if (name == "currentStage" && own) out.k = VK::Stage;
        else if (name == "globalOffset" || name == "globalOffsets") out = ns("zero");
        else if (name == "originalPosition") out = base;
        else if (name == "zIndex") {
            useHelper("hx_refresh");
            out = numVal("(hx_z[" + layerKey(base) + "] or 0)");
            out.path = "layer:" + layerKey(base);
        } else if (name == "cameraFocusPoint") out = lua(useHelper("hx_cameraPoint") + "(" + tag + ")");
        else if (name == "characterType") out = readonly(name, strVal(useHelper("hx_characterType") + "(" + tag + ")"));
        else if (name == "useRenderTexture" || name == "ignoreExclusionPref" || name == "trainPassing") out = deadVal("sprite." + name);
        else if (name == "library" && !lit.empty()) out = ns("atlas:" + lit);
        else if (name == "library") out = deadVal("sprite.library");
        else if (lit == "vocals" && name == "playerVolume") { out = objLit("vocals"); out.segs.push_back({true, ".volume"}); }
        else if (lit == "vocals" && name == "opponentVolume") { out = objLit("opponentVocals"); out.segs.push_back({true, ".volume"}); }
        else return false;
        return true;
    }

    bool adaptGame(const std::string& name, Val& out) {
        static const std::map<std::string, std::string> gameOver = {{"gameOverSong", "loopSoundName"}, {"lossSFX", "deathSoundName"},
            {"retrySFX", "endSoundName"}};
        auto over = gameOver.find(name);
        if (codename_ && over != gameOver.end()) {
            out = clsVal("substates.GameOverSubstate");
            out.segs.push_back({true, over->second});
        } else if (name == "isChartingMode" || (codename_ && name == "chartingMode")) {
            out = clsVal("states.PlayState");
            out.segs.push_back({true, "chartingMode"});
        } else if (name == "gameplayState") out = gameRoot();
        else if (name == "allowPause") out = gameProp("canPause");
        else if (name == "isPlayerDying") out = gameProp("isDead");
        else if (name == "isPracticeMode") out = gameProp("practiceMode");
        else if (name == "daPixelZoom") {
            out = clsVal("states.PlayState");
            out.segs.push_back({true, name});
        } else if (name == "seenCutscene") out = lua("seenCutscene");
        else if (name == "isMinimalMode") out = readonly(name, lua("false"));
        else if (name == "currentVariation") out = readonly(name, strVal(useHelper("hx_variation") + "()"));
        else if (name == "curCameraTarget" && codename_) out = readonly(name, numVal("(mustHitSection and 1 or 0)"));
        else if (name == "playCutscenes" && codename_) out = readonly(name, lua("isStoryMode"));
        else if (name == "controls") out = ns("controls");
        else if (name == "opponentStrumline") out = ns("strumline:opponentStrums");
        else if (name == "playerStrumline") out = ns("strumline:playerStrums");
        else if (name == "disableKeys" || name == "subtitles" || name == "justUnpaused" || (codename_ && (name == "maxCamZoom" || name == "enableCameraHacks" || name == "scripts" || name == "enablePixelUI" || name == "strumLines")))
            out = deadVal("PlayState." + name);
        else return false;
        return true;
    }

    Val strumlineField(const std::string& group, const std::string& name) {
        if (name == "members" || name == "strumlineNotes" || name == "visible" || name == "length" || name == "notes") {
            Val v = objLit(name == "notes" ? "notes" : group);
            if (name != "strumlineNotes" && name != "notes") v.segs.push_back({true, "." + name});
            return v;
        }
        if (name == "width") return numVal("448");
        if (name == "height") return numVal("112");
        if (name == "x" || name == "y" || name == "alpha") {
            Val v = numVal("getPropertyFromGroup(" + luaStr(group) + ", 0, " + luaStr(name) + ")");
            v.path = "strum:" + name;
            v.cls = group;
            return v;
        }
        return deadVal("strumline." + name);
    }

    Val controlField(const std::string& raw) {
        std::string name = lowerText(raw);
        std::string call = "keyPressed(";
        if (name.size() > 2 && name.compare(name.size() - 2, 2, "_p") == 0) {
            call = "keyJustPressed(";
            name.resize(name.size() - 2);
        } else if (name.size() > 2 && name.compare(name.size() - 2, 2, "_r") == 0) {
            call = "keyReleased(";
            name.resize(name.size() - 2);
        }
        static const std::set<std::string> taps = {"accept", "back", "pause", "reset", "cutscene_next", "cutscene_advance"};
        if (taps.count(name)) call = "keyJustPressed(";
        if (name == "cutscene_next" || name == "cutscene_advance") name = "accept";
        if (name.compare(0, 5, "note_") == 0) name = name.substr(5);
        else if (codename_ && (name == "left" || name == "right" || name == "up" || name == "down")) name = "ui_" + name;
        return callVal(call + luaStr(name) + ")");
    }

    Val field(const Val& rawBase, const std::string& name, int line) {
        Val base = asObj(rawBase);
        switch (base.k) {
            case VK::Lua: {
                if (!base.dead.empty()) return base;
                if (name == "length") {
                    Val v = numVal("#" + rd(base, P_UN), P_UN);
                    return v;
                }
                if (base.tagKind == "timer" || base.tagKind == "tween") {
                    if (name == "finished" && base.tagKind == "timer") return lua("(getProperty(" + prefix(base) + " .. '.finished') ~= false)");
                    return deadVal(base.tagKind + "." + name);
                }
                if (base.tagKind == "sound") {
                    if (name == "volume") return numVal("getSoundVolume(" + rd(base) + ")");
                    if (name == "time") return numVal("getSoundTime(" + rd(base) + ")");
                }
                if (isIdent(name) && !kLuaKeywords.count(name)) return lua(prefix(base) + "." + name);
                return lua(prefix(base) + "[" + luaStr(name) + "]");
            }
            case VK::Obj: {
                Val v = base;
                Val adapted;
                if (adaptObj(base, name, adapted)) return adapted;
                std::string f = name;
                if (base.segs.size() == 1 && f == "danceEvery") f = "danceEveryNumBeats";
                if (base.segs.size() == 1 && f == "hasDanced") f = "danced";
                if (f == "characterId") f = "curCharacter";
                if (f == "singTimeSteps") f = "singDuration";
                if (base.shader && base.segs.size() == 1 && f != "data") return shaderRead(base, f);
                if (base.shader && !base.path.empty() && base.path != "data" && f == "value") return base;
                if (base.shader && f != "data") {
                    Val v = base;
                    v.path = f;
                    return v;
                }
                if (base.shader) {
                    Val v = base;
                    v.path = "data";
                    v.segs.push_back({true, ".data"});
                    return v;
                }
                v.segs.push_back({true, "." + f});
                return v;
            }
            case VK::Game:
                if (base.segs.empty()) return gameField(base, name);
                {
                    Val v = base;
                    v.segs.push_back({true, "." + name});
                    return v;
                }
            case VK::Cls: {
                if (base.segs.empty()) {
                    static const std::set<std::string> suffixes = {"musicSuffix", "blueBallSuffix", "animationSuffix", "script"};
                    std::string owner = lastSegment(base.cls);
                    if ((owner == "GameOverSubstate" || owner == "PauseSubState") && suffixes.count(name)) {
                        static const std::map<std::string, std::string> sources = {{"GameOverSubstate.blueBallSuffix", "deathSoundName'), 13)"},
                            {"GameOverSubstate.musicSuffix", "loopSoundName'), 9)"}, {"PauseSubState.musicSuffix", "songName') or 'breakfast', 10)"}};
                        auto source = sources.find(owner + "." + name);
                        Val v = strVal(source == sources.end() ? "''" : "string.sub(getPropertyFromClass(" + luaStr(base.cls) + ", '" + source->second);
                        v.path = "suffix:" + owner + "." + name;
                        return v;
                    }
                    if (owner == "HapticUtil") return lua("false");
                }
                static const std::set<std::string> gone = {"mustNotExit", "hasPlayedDeathQuote", "smoothTransitionData"};
                if (gone.count(name)) return deadVal(lastSegment(base.cls) + "." + name);
                Val v = base;
                v.segs.push_back({true, "." + name});
                return v;
            }
            case VK::Ns:
                return nsField(base, name, line);
            case VK::Event: {
                Val v = base;
                v.path += v.path.empty() ? name : "." + name;
                return v;
            }
            case VK::Stage:
                throw Unsupported{"stage." + name + " has no Lua equivalent"};
        }
        return base;
    }

    static std::string member(const std::string& tag, const std::string& name) {
        return quoted(tag) ? luaStr(tag.substr(1, tag.size() - 2) + "." + name) : tag + " .. " + luaStr("." + name);
    }

    Val shaderRead(const Val& base, const std::string& name) {
        Val v = numVal("callMethod(" + member(tagExpr(base), "getFloat") + ", {" + luaStr(name) + "})");
        v.path = "shader:" + name;
        v.cls = tagExpr(base);
        return v;
    }

    std::string shaderWrite(const std::string& tag, const std::string& name, const Val& value) {
        std::string code = rd(value);
        std::string setter = code == "true" || code == "false" ? "setBool" : value.arr || (!code.empty() && code[0] == '{') ? "setFloatArray" : "setFloat";
        return "callMethod(" + member(tag, setter) + ", {" + luaStr(name) + ", " + code + "})";
    }

    std::string objArg(const Val& v) {
        if (v.k == VK::Obj || v.k == VK::Game) {
            if (v.segs.empty()) throw Unsupported{"PlayState itself can't be passed around in Lua"};
            return "instanceArg(" + (v.k == VK::Obj && v.segs.size() == 1 ? tagExpr(v) : pathExpr(v)) + ")";
        }
        return rd(v);
    }

    Val ev(const HxPtr& n) {
        switch (n->k) {
            case HxK::Null: return lua("nil");
            case HxK::True: return lua("true");
            case HxK::False: return lua("false");
            case HxK::Int: {
                Val v = numVal(numText(n->num));
                if (n->s.size() > 2 && (n->s[1] == 'x' || n->s[1] == 'X')) {
                    std::string hex = n->s.substr(2);
                    for (char& c : hex) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    if (hex.size() >= 6) v.hex = hex.substr(hex.size() - 6);
                    if (hex.size() == 8) v.lua = "getColorFromHex(" + luaStr(v.hex) + ")";
                }
                return v;
            }
            case HxK::Float: return numVal(numText(n->num));
            case HxK::Str: return stringVal(n);
            case HxK::Regex: throw Unsupported{"regular expressions have no Lua equivalent"};
            case HxK::Ident: return ident(n->s, n->line);
            case HxK::This:
                if (self()) {
                    usesSelf_ = true;
                    return objExpr("hx_self");
                }
                if (kind_ == "stage") {
                    Val v;
                    v.k = VK::Stage;
                    return v;
                }
                if (codename_ && !script_.hasClass) return gameRoot();
                throw Unsupported{"\"this\" can't be passed around in Lua"};
            case HxK::Super:
                if (self()) {
                    usesSelf_ = true;
                    return objExpr("hx_self");
                }
                throw Unsupported{"super has no Lua equivalent"};
            case HxK::Field: {
                if (n->a->k == HxK::This) {
                    auto f = fields_.find(n->s);
                    if (f != fields_.end()) return symVal(f->second);
                    auto m = methods_.find(n->s);
                    if (m != methods_.end()) return lua(m->second);
                    return global(n->s, n->line);
                }
                if (n->a->k == HxK::Ident && n->a->s == "FlxG" && n->s == "save") throw Dropped{"FlxG.save"};
                return field(ev(n->a), n->s, n->line);
            }
            case HxK::Call: return call(n);
            case HxK::Index: return index(n);
            case HxK::New: return construct(n);
            case HxK::Unop: return unop(n);
            case HxK::Postfix: return increment(n, true);
            case HxK::Binop: return binop(n);
            case HxK::Assign: return assignExpr(n);
            case HxK::Ternary: {
                std::string c = L(n->a, P_AND);
                if (c == "true" || c == "(true)") return ev(n->b);
                if (c == "false" || c == "(false)") return ev(n->c);
                Val b = ev(n->b);
                Val e = ev(n->c);
                std::string bs = rd(b, P_AND);
                std::string es = rd(e, P_OR + 1);
                Val v;
                bool truthy = b.isNum || b.str || b.arr || b.map || bs == "true" || (b.k == VK::Obj && b.segs.size() == 1) || (!bs.empty() && bs[0] == '{');
                if (!truthy) v = lua("(function() if " + L(n->a) + " then return " + rd(b) + " end return " + rd(e) + " end)()");
                else v = lua(c + " and " + bs + " or " + es, P_OR);
                v.str = b.str && e.str;
                v.isNum = b.isNum && e.isNum;
                v.arr = b.arr && e.arr;
                if (b.k == VK::Obj && b.segs.size() == 1 && (e.k == VK::Obj || es == "nil")) v.spr = true;
                return v;
            }
            case HxK::ArrayLit: {
                Val v = lua("{" + argList(n->list) + "}");
                v.arr = true;
                for (const HxPtr& item : n->list) if (isCreation(item)) v.sprArr = true;
                return v;
            }
            case HxK::MapLit: {
                std::string out = "{";
                for (size_t i = 0; i + 1 < n->list.size(); i += 2) {
                    if (i) out += ", ";
                    out += "[" + L(n->list[i]) + "] = " + L(n->list[i + 1]);
                }
                Val v = lua(out + "}");
                v.map = true;
                return v;
            }
            case HxK::ObjLit: {
                std::string out = "{";
                for (size_t i = 0; i < n->keys.size(); i++) {
                    if (i) out += ", ";
                    std::string key = n->keys[i];
                    out += (isIdent(key) && !kLuaKeywords.count(key) ? key : "[" + luaStr(key) + "]") + " = " + L(n->list[i]);
                }
                return lua(out + "}");
            }
            case HxK::Func: return lua(function(n->params, n->b, {}), 0);
            case HxK::Cast: return ev(n->a);
            case HxK::Paren: {
                Val v = ev(n->a);
                return v;
            }
            case HxK::If: {
                if (!n->c) throw Unsupported{"an if without else has no value"};
                std::string c = L(n->a);
                Val b = valueOfBranch(n->b);
                Val e = valueOfBranch(n->c);
                return lua("(function() if " + c + " then return " + rd(b) + " end return " + rd(e) + " end)()");
            }
            case HxK::Is: return typeCheck(ev(n->a), n->type);
            case HxK::Switch: return switchValue(n);
            case HxK::Block: return blockValue(n);
            case HxK::Comprehension: return comprehension(n);
            default:
                throw Unsupported{"this expression has no Lua equivalent"};
        }
    }

    Val typeCheck(const Val& v, const std::string& rawType) {
        std::string t = lastSegment(rawType.substr(0, rawType.find('<')));
        if (!v.dead.empty()) return lua("false");
        if (v.k == VK::Event || v.k == VK::Ns || v.k == VK::Stage) throw Dropped{"the " + t + " type check"};
        if (v.k == VK::Obj && v.segs.size() == 1) return lua(t == "String" || t == "Int" || t == "Float" || t == "Array" || t == "Bool" ? "false" : "true");
        if (t == "String") return lua("type(" + rd(v) + ") == 'string'", P_CMP);
        if (t == "Int" || t == "Float") return lua("type(" + rd(v) + ") == 'number'", P_CMP);
        if (t == "Bool") return lua("type(" + rd(v) + ") == 'boolean'", P_CMP);
        if (t == "Array" || t == "Map") return lua("type(" + rd(v) + ") == 'table'", P_CMP);
        throw Unsupported{"\"is\" checks against " + t + " have no Lua equivalent"};
    }

    std::string valueBody(const std::vector<HxPtr>& list) {
        if (list.empty()) return "return nil";
        Out o;
        pushScope();
        try {
            for (size_t i = 0; i + 1 < list.size(); i++) statement(list[i], o, false);
            const HxPtr& tail = list.back();
            if (tail->k == HxK::Return || tail->k == HxK::Throw) {
                statement(tail, o, true);
            } else {
                std::vector<std::string> pre;
                auto* saved = pre_;
                pre_ = &pre;
                std::string value;
                try {
                    Val v = ev(tail);
                    value = !v.dead.empty() || v.none ? "nil" : rd(v);
                } catch (...) {
                    pre_ = saved;
                    throw;
                }
                pre_ = saved;
                for (const std::string& l : pre) o.line(l);
                o.line("return " + value);
            }
        } catch (...) {
            popScope();
            throw;
        }
        popScope();
        std::string out;
        for (const std::string& l : o.lines) out += (out.empty() ? "" : " ") + l;
        return out;
    }

    Val blockValue(const HxPtr& n) { return lua("(function() " + valueBody(n->list) + " end)()"); }

    Val switchValue(const HxPtr& n) {
        counter_++;
        std::string sw = "hx_sw" + std::to_string(counter_);
        std::string out = "(function() local " + sw + " = " + L(n->a);
        const HxCase* other = nullptr;
        bool first = true;
        for (const HxCase& c : n->cases) {
            std::string capture;
            std::string cond;
            if (isWildcard(c)) {
                other = &c;
                continue;
            }
            pushScope();
            try {
                cond = caseCondition(c, sw, capture);
                std::string body = valueBody(c.body);
                out += std::string(first ? " if " : " elseif ") + cond + " then " + body;
            } catch (...) {
                popScope();
                throw;
            }
            popScope();
            first = false;
        }
        if (other) out += first ? " " + valueBody(other->body) : " else " + valueBody(other->body);
        if (!first) out += " end";
        return lua(out + " end)()");
    }

    static bool isWildcard(const HxCase& c) {
        if (c.guard) return false;
        if (c.isDefault) return true;
        for (const HxPtr& v : c.values) if (v->k == HxK::Ident && v->s == "_") return true;
        return false;
    }

    std::string patternTest(const HxPtr& raw, const std::string& subject) {
        HxPtr v = raw;
        while (v->k == HxK::Paren) v = v->a;
        if (v->k == HxK::Binop && v->s == "|") return patternTest(v->a, subject) + " or " + patternTest(v->b, subject);
        if (v->k == HxK::Ident && v->s == "_") return "true";
        if (v->k == HxK::ArrayLit) {
            std::string out = "#" + subject + " == " + std::to_string(v->list.size());
            for (size_t i = 0; i < v->list.size(); i++) {
                std::string item = patternTest(v->list[i], subject + "[" + std::to_string(i + 1) + "]");
                if (item == "true") continue;
                out += " and " + (item.find(" or ") == std::string::npos ? item : "(" + item + ")");
            }
            return out;
        }
        if (v->k == HxK::Ident && !std::isupper(static_cast<unsigned char>(v->s[0])) && !findSym(v->s) && !fields_.count(v->s)) {
            declare(v->s).lua = subject;
            return "true";
        }
        if (v->k == HxK::Call || v->k == HxK::ObjLit) throw Unsupported{"pattern matching has no Lua equivalent"};
        return subject + " == " + L(v, P_CMP + 1);
    }

    std::string caseCondition(const HxCase& c, const std::string& sw, std::string&) {
        std::string cond;
        bool several = false;
        for (const HxPtr& v : c.values) {
            std::string test = patternTest(v, sw);
            if (test == "true") {
                cond = "true";
                several = false;
                break;
            }
            if (!cond.empty()) several = true;
            if (test.find(" or ") != std::string::npos) several = true;
            cond += (cond.empty() ? "" : " or ") + (test.find(" and ") != std::string::npos ? "(" + test + ")" : test);
        }
        if (c.guard) {
            std::string guard = L(c.guard, P_AND + 1);
            if (cond.empty() || cond == "true") cond = guard;
            else cond = (several ? "(" + cond + ")" : cond) + " and " + guard;
        }
        return cond.empty() ? "true" : cond;
    }

    Val comprehension(const HxPtr& n) {
        HxPtr loop = n->a;
        if (!loop || loop->k != HxK::For) throw Unsupported{"this array comprehension has no Lua equivalent"};
        std::function<std::string(const HxPtr&)> leaf = [&](const HxPtr& b) -> std::string {
            if (b->k == HxK::Block && b->list.size() == 1) return leaf(b->list[0]);
            if (b->k == HxK::If && !b->c) return "if " + L(b->a) + " then " + leaf(b->b) + " end";
            if (b->k == HxK::For || b->k == HxK::Block || b->k == HxK::While) throw Unsupported{"nested comprehensions have no Lua equivalent"};
            return "hx_out[#hx_out + 1] = " + L(b);
        };
        HxPtr range = loop->a;
        while (range->k == HxK::Paren) range = range->a;
        pushScope();
        std::string head;
        std::string var = safe(loop->names[0]);
        bool spr = false;
        if (loop->names.size() == 1 && range->k == HxK::Binop && range->s == "...") {
            head = "for " + var + " = " + L(range->a) + ", " + L(range->b, P_ADD) + " - 1 do ";
        } else if (loop->names.size() == 1) {
            Val coll = ev(loop->a);
            if (coll.k != VK::Lua) {
                popScope();
                throw Unsupported{"only Lua tables can be looped over in Lua"};
            }
            spr = coll.sprArr || looksSprite(loop->names[0], "");
            head = "for _, " + var + " in " + (coll.map ? "pairs(" : "ipairs(") + rd(coll) + ") do ";
        } else {
            popScope();
            throw Unsupported{"this array comprehension has no Lua equivalent"};
        }
        Sym& s = declare(loop->names[0]);
        s.lua = var;
        s.spr = spr;
        std::string inner;
        try {
            inner = leaf(loop->b);
        } catch (...) {
            popScope();
            throw;
        }
        popScope();
        Val v = lua("(function() local hx_out = {} " + head + inner + " end return hx_out end)()");
        v.arr = true;
        return v;
    }

    Val valueOfBranch(const HxPtr& n) {
        if (n->k == HxK::Block && n->list.size() == 1) return ev(n->list[0]);
        return ev(n);
    }

    Val stringVal(const HxPtr& n) {
        if (n->parts.empty()) {
            Val v = strVal(luaStr(n->s));
            std::string hex;
            if ((n->s.size() == 7 && n->s[0] == '#') || n->s.size() == 6) {
                std::string h = n->s.size() == 7 ? n->s.substr(1) : n->s;
                bool ok = true;
                for (char c : h) if (!std::isxdigit(static_cast<unsigned char>(c))) ok = false;
                if (ok) {
                    for (char& c : h) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    v.hex = h;
                }
            }
            return v;
        }
        std::string out;
        for (const HxStrPart& p : n->parts) {
            std::string piece;
            if (p.isExpr) {
                Val v = ev(p.expr);
                piece = v.str ? rd(v, P_CAT + 1) : "tostring(" + rd(v) + ")";
            } else {
                if (p.text.empty()) continue;
                piece = luaStr(p.text);
            }
            if (!out.empty()) out += " .. ";
            out += piece;
        }
        if (out.empty()) out = "''";
        return strVal(out, P_CAT);
    }

    Val unop(const HxPtr& n) {
        if (n->s == "++" || n->s == "--") return increment(n, false);
        if (n->s == "!") {
            std::string inner = L(n->a, P_UN);
            if (inner == "true") return lua("false");
            if (inner == "false") return lua("true");
            return lua("not " + inner, P_UN);
        }
        if (n->s == "-") {
            Val v = numVal("-" + L(n->a, P_UN), P_UN);
            return v;
        }
        return numVal("bit.bnot(" + L(n->a) + ")");
    }

    Val increment(const HxPtr& n, bool postfix) {
        std::string op = n->s == "++" ? "+" : "-";
        std::string target = L(n->a);
        Out o;
        assignTo(n->a, op == "+" ? "+=" : "-=", numVal("1"), o);
        std::string body;
        for (const std::string& l : o.lines) body += l + " ";
        if (postfix) return numVal("(function() local hx_v = " + target + " " + body + "return hx_v end)()");
        return numVal("(function() " + body + "return " + target + " end)()");
    }

    Val binop(const HxPtr& n) {
        const std::string& op = n->s;
        if (op == "+") {
            Val a = ev(n->a);
            Val b = ev(n->b);
            if (a.str || b.str) {
                std::string as = a.str || a.isNum ? rd(a, P_CAT + 1) : "tostring(" + rd(a) + ")";
                if (a.str && a.prec == P_CAT) as = rd(a, P_CAT);
                std::string bs = b.str || b.isNum ? rd(b, P_CAT) : "tostring(" + rd(b) + ")";
                if (a.str && b.str && quoted(as) && quoted(bs)) return strVal(as.substr(0, as.size() - 1) + bs.substr(1));
                return strVal(as + " .. " + bs, P_CAT);
            }
            if (a.k == VK::Lua && b.k == VK::Lua && !a.isNum && !b.isNum && isIdent(a.lua) && isIdent(b.lua))
                return lua(useHelper("hx_add") + "(" + a.lua + ", " + b.lua + ")");
            return numVal(rd(a, P_ADD) + " + " + rd(b, P_ADD + 1), P_ADD);
        }
        if (op == "-") return numVal(L(n->a, P_ADD) + " - " + L(n->b, P_ADD + 1), P_ADD);
        if (op == "*" || op == "/") {
            Val left = ev(n->a);
            Val right = ev(n->b);
            if (right.k == VK::Lua && right.lua == "1") return numVal(rd(left, P_MUL), P_MUL);
            if (left.k == VK::Lua && left.lua == "1" && op == "*") return numVal(rd(right, P_MUL), P_MUL);
            return numVal(rd(left, P_MUL) + " " + op + " " + rd(right, P_MUL + 1), P_MUL);
        }
        if (op == "%") {
            HxPtr left = n->a;
            while (left->k == HxK::Paren) left = left->a;
            if ((left->k == HxK::Binop && left->s == "-") || (left->k == HxK::Unop && left->s == "-")) return numVal("math.fmod(" + L(n->a) + ", " + L(n->b) + ")");
            return numVal(L(n->a, P_MUL) + " % " + L(n->b, P_MUL + 1), P_MUL);
        }
        if (op == "==" || op == "!=") {
            bool eq = op == "==";
            if (n->b->k == HxK::Null || n->a->k == HxK::Null) {
                const HxPtr& other = n->b->k == HxK::Null ? n->a : n->b;
                Val v = asObj(ev(other));
                if (!v.dead.empty()) {
                    noteDead(v.dead);
                    return lua(eq ? "true" : "false");
                }
                if (v.k == VK::Event) return lua(eq ? "false" : "true");
                if ((v.k == VK::Game && v.segs.empty()) || v.k == VK::Stage || (v.k == VK::Ns && (v.cls == "conductor" || v.cls == "song"))) return lua(eq ? "false" : "true");
                if (v.k == VK::Obj && v.segs.size() == 1) {
                    std::string check;
                    std::string exists = v.text ? "luaTextExists(" : v.hx ? useHelper("hx_exists") + "(" : "luaSpriteExists(";
                    if (v.segs[0].lit && usedTags_.count(v.segs[0].text)) check = exists + tagExpr(v) + ")";
                    else if (!v.segs[0].lit && !isIdent(v.segs[0].text)) check = useHelper("hx_exists") + "(" + tagExpr(v) + ")";
                    else if (!v.segs[0].lit) check = tagExpr(v) + " ~= nil and " + (v.text || v.hx ? exists : useHelper("hx_exists") + "(") + tagExpr(v) + ")";
                    else check = "getProperty(" + luaStr(v.segs[0].text + ".alpha") + ") ~= nil";
                    if (eq) return lua("not (" + check + ")", P_UN);
                    return lua(check, check.find(" and ") != std::string::npos ? P_AND : P_CMP);
                }
                nullCheck_ = true;
                std::string subject = rd(v, P_CMP + 1);
                nullCheck_ = false;
                return lua(subject + (eq ? " == nil" : " ~= nil"), P_CMP);
            }
            return lua(L(n->a, P_CMP + 1) + (eq ? " == " : " ~= ") + L(n->b, P_CMP + 1), P_CMP);
        }
        if (op == "<" || op == ">" || op == "<=" || op == ">=") return lua(L(n->a, P_CMP + 1) + " " + op + " " + L(n->b, P_CMP + 1), P_CMP);
        if (op == "&&") {
            std::string a = L(n->a, P_AND);
            if (a == "false") return lua("false");
            Val right = ev(n->b);
            std::string b = rd(right, P_AND + 1);
            if (a == "true") return lua(rd(right, P_AND), P_AND);
            if (b == "true") return lua(a, P_AND);
            return lua(a + " and " + b, P_AND);
        }
        if (op == "||") {
            std::string a = L(n->a, P_OR);
            if (a == "true") return lua("true");
            Val right = ev(n->b);
            std::string b = rd(right, P_OR + 1);
            if (a == "false") return lua(rd(right, P_OR), P_OR);
            if (b == "false") return lua(a, P_OR);
            return lua(a + " or " + b, P_OR);
        }
        if (op == "??") return lua(useHelper("hx_coalesce") + "(" + L(n->a) + ", " + L(n->b) + ")");
        static const std::map<std::string, std::string> bits = {{"&", "bit.band"}, {"|", "bit.bor"}, {"^", "bit.bxor"}, {"<<", "bit.lshift"},
            {">>", "bit.arshift"}, {">>>", "bit.rshift"}};
        auto b = bits.find(op);
        if (b != bits.end()) return numVal(b->second + "(" + L(n->a) + ", " + L(n->b) + ")");
        throw Unsupported{"the " + op + " operator has no Lua equivalent here"};
    }

    Val index(const HxPtr& n) {
        Val base = ev(n->a);
        if (base.k == VK::Event) {
            if (n->b->k == HxK::Int) {
                base.path += "[" + numText(n->b->num) + "]";
                return base;
            }
            throw Unsupported{"a computed event index has no Psych equivalent"};
        }
        if (!base.dead.empty()) return base;
        if (base.k == VK::Ns && base.cls == "zero") return numVal("0");
        base = asObj(base);
        if (base.k == VK::Obj || base.k == VK::Game || base.k == VK::Cls) {
            Val v = base;
            if (n->b->k == HxK::Int) v.segs.push_back({true, "[" + numText(n->b->num) + "]"});
            else {
                v.segs.push_back({true, "["});
                v.segs.push_back({false, L(n->b)});
                v.segs.push_back({true, "]"});
            }
            return v;
        }
        if (base.k != VK::Lua) throw Unsupported{"this index has no Lua equivalent"};
        Val idx = ev(n->b);
        std::string key;
        if (base.map || idx.str) key = rd(idx);
        else if (n->b->k == HxK::Int) key = numText(n->b->num + 1);
        else key = rd(idx, P_ADD) + " + 1";
        Val v = lua(prefix(base) + "[" + key + "]");
        if (base.sprArr) v.spr = true;
        if (base.elem == "str") v.str = true;
        else if (base.elem == "num") v.isNum = true;
        else v.tagKind = base.elem;
        return v;
    }

    std::string takeTag(const std::string& prefix) {
        if (!wantTag_.empty()) {
            std::string t = wantTag_;
            wantTag_.clear();
            return t;
        }
        return newTag(prefix);
    }

    Val makeTagValue(const std::string& tag) {
        if (tag.size() >= 2 && tag.front() == '\'' && tag.back() == '\'' && tag.find(" .. ") == std::string::npos) {
            Val v = objLit(tag.substr(1, tag.size() - 2));
            return v;
        }
        if (isIdent(tag)) return objExpr(tag);
        throw Unsupported{"internal: tag expression must be stored first"};
    }

    std::string storedTag(const std::string& prefix) {
        std::string tag = takeTag(prefix);
        if (tag.find(" .. ") != std::string::npos) {
            counter_++;
            std::string name = "hx_t" + std::to_string(counter_);
            emitPre("local " + name + " = " + tag);
            return name;
        }
        return tag;
    }

    std::string bringTable(const std::vector<std::pair<std::string, std::string>>& items) {
        if (items.empty()) return "";
        std::string out;
        std::set<std::string> seen;
        for (const auto& item : items) {
            if (!seen.insert(item.first).second) continue;
            out += (out.empty() ? "" : ", ") + item.first + " = " + item.second;
        }
        return ", {" + out + "}";
    }

    std::string haxeQuote(const std::string& text) {
        std::string out = "\"";
        for (char c : text) {
            if (c == '"' || c == '\\') out += '\\';
            if (c == '\n') out += "\\n";
            else out += c;
        }
        return out + "\"";
    }

    static bool pure(const std::string& code) {
        for (size_t i = 1; i < code.size(); i++) {
            if (code[i] != '(' || !(std::isalnum(static_cast<unsigned char>(code[i - 1])) || code[i - 1] == '_')) continue;
            size_t from = i;
            while (from > 0 && (std::isalnum(static_cast<unsigned char>(code[from - 1])) || code[from - 1] == '_')) from--;
            std::string name = code.substr(from, i - from);
            static const std::set<std::string> safe = {"and", "or", "not", "hx_exists", "hx_indexOf", "hx_contains", "hx_startsWith", "hx_endsWith", "tostring",
                "luaSpriteExists", "luaTextExists", "hx_variation", "hx_characterType"};
            bool getter = name.compare(0, 3, "get") == 0 && name.compare(0, 9, "getRandom") != 0;
            if (!getter && !safe.count(name) && name.compare(0, 3, "key") != 0) return false;
        }
        return code.find("function") == std::string::npos;
    }

    static bool quoted(const std::string& code) { return code.size() >= 2 && code.front() == '\'' && code.back() == '\'' && code.find("' .. ") == std::string::npos && code.find(" .. '") == std::string::npos; }

    std::string haxeOf(const Val& raw, std::vector<std::pair<std::string, std::string>>& bring, std::set<std::string>& imports) {
        Val v = asObj(raw);
        if (!v.dead.empty()) throw Dropped{v.dead};
        if (v.k == VK::Obj) {
            std::string tag = literalTag(v);
            std::string rest;
            bool simple = true;
            for (size_t i = 1; i < v.segs.size(); i++) {
                if (!v.segs[i].lit) simple = false;
                rest += v.segs[i].text;
            }
            static const std::set<std::string> fields = {"boyfriend", "dad", "gf", "camGame", "camHUD", "camOther", "iconP1", "iconP2", "healthBar", "scoreTxt",
                "timeBar", "timeTxt", "botplayTxt", "vocals", "camFollow", "healthBar.bg"};
            if (!simple) throw Unsupported{"this object can't be reached from Haxe code"};
            if (!tag.empty()) return (fields.count(tag) ? "game." + tag : "getVar(" + haxeQuote(tag) + ")") + rest;
            counter_++;
            std::string name = "hx_o" + std::to_string(counter_);
            bring.push_back({name, v.segs[0].text});
            imports.insert("psychlua.LuaUtils");
            return "LuaUtils.getObjectDirectly(" + name + ")" + rest;
        }
        if (v.k == VK::Game) {
            std::string out = "game";
            for (size_t i = 0; i < v.segs.size(); i++) {
                if (!v.segs[i].lit) throw Unsupported{"this object can't be reached from Haxe code"};
                out += (i ? "" : ".") + v.segs[i].text;
            }
            return out;
        }
        if (v.k == VK::Cls) {
            std::string name = lastSegment(v.cls);
            if (!kHaxeGlobals.count(name)) imports.insert(v.cls);
            for (const Seg& seg : v.segs) {
                if (!seg.lit) throw Unsupported{"this object can't be reached from Haxe code"};
                name += seg.text;
            }
            return name;
        }
        std::string code = rd(v);
        if (quoted(code) && code.find('\\') == std::string::npos) return haxeQuote(code.substr(1, code.size() - 2));
        char* end = nullptr;
        std::strtod(code.c_str(), &end);
        if (!code.empty() && end && *end == '\0' && code != "nan" && code != "inf") return code;
        if (code == "true" || code == "false") return code;
        if (code == "nil") return "null";
        counter_++;
        std::string name = "hx_a" + std::to_string(counter_);
        bring.push_back({name, code});
        return name;
    }

    std::string haxeArg(const HxPtr& n, std::vector<std::pair<std::string, std::string>>& bring, std::set<std::string>& imports) {
        if (n->k == HxK::Paren) return haxeArg(n->a, bring, imports);
        if (n->k == HxK::Func) return bridged(n, bring);
        if (n->k == HxK::Ident && methods_.count(n->s) && !findSym(n->s) && !fields_.count(n->s)) return bridgedMethod(n->s);
        if (n->k == HxK::New) {
            std::string gone = missingClass(n->s);
            if (!gone.empty()) throw Dropped{gone};
            std::string out = "new " + haxeClass(n->s, imports) + "(";
            for (size_t i = 0; i < n->list.size(); i++) out += (i ? ", " : "") + haxeArg(n->list[i], bring, imports);
            return out + ")";
        }
        if (n->k == HxK::ArrayLit) {
            std::string out = "[";
            for (size_t i = 0; i < n->list.size(); i++) out += (i ? ", " : "") + haxeArg(n->list[i], bring, imports);
            return out + "]";
        }
        if (n->k == HxK::ObjLit) {
            std::string out = "{";
            for (size_t i = 0; i < n->list.size(); i++) out += (i ? ", " : "") + n->keys[i] + ": " + haxeArg(n->list[i], bring, imports);
            return out + "}";
        }
        if (heldCall(n)) {
            std::string out = haxeClass(n->a->a->s, imports) + "." + n->a->s + "(";
            bool nested = inHeld_;
            inHeld_ = true;
            for (size_t i = 0; i < n->list.size(); i++) out += (i ? ", " : "") + haxeArg(n->list[i], bring, imports);
            inHeld_ = nested;
            return out + ")";
        }
        if (inHeld_ && n->k == HxK::Call && (n->a->k == HxK::Field || (n->a->k == HxK::Ident && self() && !methods_.count(n->a->s) && !findSym(n->a->s)))) {
            Val owner;
            if (n->a->k == HxK::Ident) {
                usesSelf_ = true;
                owner = objExpr("hx_self");
            } else {
                owner = asObj(ev(n->a->a));
            }
            if (owner.k == VK::Obj) {
                std::string out = haxeOf(owner, bring, imports) + "." + n->a->s + "(";
                for (size_t i = 0; i < n->list.size(); i++) out += (i ? ", " : "") + haxeArg(n->list[i], bring, imports);
                return out + ")";
            }
        }
        if (n->k == HxK::Call && n->a->k == HxK::Field && n->a->a->k == HxK::Ident) {
            const std::string& owner = n->a->a->s;
            std::string real = importOf(owner);
            bool paths = owner == "Paths" || lastSegment(real) == "Paths";
            static const std::set<std::string> loaders = {"image", "getSparrowAtlas", "getPackerAtlas", "sound", "music", "font"};
            if (paths && loaders.count(n->a->s)) {
                std::string key = n->list.empty() ? "''" : haxeArg(n->list[0], bring, imports);
                return "Paths." + n->a->s + "(" + key + ")";
            }
        }
        if (n->k == HxK::Field && n->a->k == HxK::Ident && (n->a->s == "FlxEase" || n->a->s == "FlxAxes" || n->a->s == "FlxTweenType")) {
            if (n->a->s == "FlxEase") return "FlxEase." + n->s;
            if (n->a->s == "FlxAxes") {
                static const std::map<std::string, std::string> axes = {{"X", "0x01"}, {"Y", "0x10"}, {"XY", "0x11"}, {"NONE", "0x00"}};
                auto it = axes.find(n->s);
                if (it != axes.end()) return it->second;
            }
            static const std::map<std::string, std::string> types = {{"PERSIST", "1"}, {"LOOPING", "2"}, {"PINGPONG", "4"}, {"ONESHOT", "8"}, {"BACKWARD", "16"}};
            auto it = types.find(n->s);
            if (it != types.end()) return it->second;
        }
        return haxeOf(ev(n), bring, imports);
    }

    std::string haxeClass(const std::string& rawName, std::set<std::string>& imports) {
        std::string base = rawName.substr(0, rawName.find('<'));
        std::string name = lastSegment(base);
        auto known = kHaxePaths.find(name);
        if (known != kHaxePaths.end()) {
            imports.insert(known->second);
            return lastSegment(known->second);
        }
        if (kHaxeGlobals.count(name)) return name;
        std::string path = base.find('.') == std::string::npos ? importOf(name) : base;
        if (path.empty()) return name;
        path = psychClass(path);
        if (path.compare(0, 7, "funkin.") == 0) throw Dropped{name};
        imports.insert(path);
        return lastSegment(path);
    }

    std::string bridged(const HxPtr& fn, std::vector<std::pair<std::string, std::string>>& bring) {
        bridge_ = true;
        counter_++;
        const std::string number = std::to_string(counter_);
        std::string id = uniq_ + "_" + number;
        std::string params;
        for (const HxParam& p : fn->params) params += (params.empty() ? "" : ", ") + p.name;
        std::string code = function(fn->params, fn->b, {});
        std::string ref = "\"" + id + "\"";
        if (loopDepth_ > 0 || !inCreate_) {
            std::string name = "hx_f" + number;
            emitPre("local " + name + " = " + uidTag(id + "_"));
            emitPre("hx_calls[" + name + "] = " + code);
            bring.push_back({name, name});
            ref = name;
        } else {
            emitPre("hx_calls['" + id + "'] = " + code);
        }
        return "function(" + params + ") { return parentLua.call(\"hxCall_" + uniq_ + "\", [" + ref + (params.empty() ? "" : ", " + params) + "]); }";
    }

    std::string bridgedMethod(const std::string& name) {
        bridge_ = true;
        registered_.insert(name);
        size_t count = 0;
        for (const HxMember& m : script_.members) if (m.isFunction && m.name == name) count = m.params.size();
        std::string params;
        for (size_t i = 0; i < count; i++) params += (i ? ", p" : "p") + std::to_string(i + 1);
        return "function(" + params + ") { return parentLua.call(\"hxCall_" + uniq_ + "\", [\"" + name + "\"" + (params.empty() ? "" : ", " + params) + "]); }";
    }

    std::string haxeRun(const std::string& body, const std::vector<std::pair<std::string, std::string>>& bring, const std::set<std::string>& imports) {
        std::string head;
        for (const std::string& path : imports) head += "import " + path + ";\n";
        return "runHaxeCode(" + longString(head + body) + bringTable(bring) + ")";
    }

    static bool hasFunction(const std::vector<HxPtr>& a) {
        for (const HxPtr& n : a) {
            if (n->k == HxK::Func) return true;
            if (n->k == HxK::ObjLit && hasFunction(n->list)) return true;
        }
        return false;
    }

    bool isMethodRef(const HxPtr& n) { return n->k == HxK::Ident && methods_.count(n->s) && !findSym(n->s) && !fields_.count(n->s); }

    bool needsHaxe(const std::vector<HxPtr>& a) {
        if (hasFunction(a)) return true;
        for (const HxPtr& n : a) {
            if (isMethodRef(n)) return true;
            if (n->k == HxK::New && !kPlainNew.count(lastSegment(n->s))) return true;
            if (n->k == HxK::ArrayLit && needsHaxe(n->list)) return true;
        }
        return false;
    }

    Val hold(const HxPtr& n) {
        std::vector<std::pair<std::string, std::string>> bring;
        std::set<std::string> imports;
        std::string t = n->k == HxK::New ? lastSegment(n->s) : "";
        std::string tag = storedTag(t == "FlxSound" ? "hxSound" : "hxObject");
        std::string code = haxeArg(n, bring, imports);
        std::string name = quoted(tag) ? haxeQuote(tag.substr(1, tag.size() - 2)) : "hx_tag";
        if (name == "hx_tag") bring.push_back({"hx_tag", tag});
        emitPre(haxeRun("setVar(" + name + ", " + code + ");", bring, imports));
        Val v = makeTagValue(tag);
        v.hx = true;
        return v;
    }

    std::string shaderKey(const HxPtr& n) {
        if (n->k == HxK::Call && !n->list.empty()) return shaderKey(n->list[0]);
        Val v = ev(n);
        return rd(v);
    }

    Val makeShader(const HxPtr& n) {
        std::string t = lastSegment(n->s);
        std::string tag = storedTag("hxShader");
        std::vector<std::pair<std::string, std::string>> bring;
        std::string name = quoted(tag) ? haxeQuote(tag.substr(1, tag.size() - 2)) : "hx_tag";
        if (name == "hx_tag") bring.push_back({"hx_tag", tag});
        if (t == "AdjustColorShader") {
            adjust_ = true;
            bring.push_back({"hx_code", "hx_adjustColor"});
            emitPre(haxeRun("setVar(" + name + ", new FlxRuntimeShader(hx_code));", bring, {}));
        } else {
            if (n->list.empty()) throw Unsupported{"new " + t + "() needs a shader name"};
            std::string key = shaderKey(n->list[0]);
            if (quoted(key)) {
                size_t slash = key.rfind('/');
                if (slash != std::string::npos) key = "'" + key.substr(slash + 1);
                size_t dot = key.rfind('.');
                if (dot != std::string::npos) key = key.substr(0, dot) + "'";
            }
            emitPre("initLuaShader(" + key + ")");
            bring.push_back({"hx_name", key});
            emitPre(haxeRun("setVar(" + name + ", game.createRuntimeShader(hx_name));", bring, {}));
        }
        Val v = makeTagValue(tag);
        v.hx = true;
        v.shader = true;
        return v;
    }

    Val construct(const HxPtr& n) {
        std::string t = lastSegment(n->s);
        const std::vector<HxPtr>& a = n->list;
        std::string gone = missingClass(n->s);
        if (!gone.empty()) return deadVal(gone);
        if (shaderName(t)) return makeShader(n);
        if (t == "FlxSprite" || t == "FlxSkewedSprite") {
            std::string tag = storedTag("hxSprite");
            std::string image = a.size() > 2 && a[2]->k != HxK::Null ? L(a[2]) : "''";
            emitPre("makeLuaSprite(" + tag + ", " + image + ", " + arg(a, 0, "0") + ", " + arg(a, 1, "0") + ")");
            return makeTagValue(tag);
        }
        if (t == "FunkinSprite") {
            std::string tag = storedTag("hxSprite");
            emitPre("makeLuaSprite(" + tag + ", '', " + arg(a, 0, "0") + ", " + arg(a, 1, "0") + ")");
            return makeTagValue(tag);
        }
        if (t == "FlxText" || t == "FunkinText") {
            std::string tag = storedTag("hxText");
            emitPre("makeLuaText(" + tag + ", " + arg(a, 3, "''") + ", " + arg(a, 2, "0") + ", " + arg(a, 0, "0") + ", " + arg(a, 1, "0") + ")");
            if (a.size() > 4) emitPre("setTextSize(" + tag + ", " + L(a[4]) + ")");
            Val v = makeTagValue(tag);
            v.text = true;
            return v;
        }
        if (t == "BGSprite") {
            std::string tag = storedTag("hxSprite");
            bool animated = a.size() > 5 && a[5]->k != HxK::Null;
            emitPre(std::string(animated ? "makeAnimatedLuaSprite(" : "makeLuaSprite(") + tag + ", " + arg(a, 0, "''") + ", " + arg(a, 1, "0") + ", " +
                    arg(a, 2, "0") + ")");
            if (a.size() > 4) emitPre("setScrollFactor(" + tag + ", " + L(a[3]) + ", " + L(a[4]) + ")");
            return makeTagValue(tag);
        }
        if (t == "FlxTimer") {
            std::string tag = storedTag("hxTimer");
            Val v = lua(tag);
            v.tagKind = "timer";
            return v;
        }
        if (t == "Map" || t == "StringMap" || t == "IntMap" || t == "ObjectMap") {
            Val v = lua("{}");
            v.map = true;
            return v;
        }
        if (t == "Array") {
            Val v = lua("{}");
            v.arr = true;
            return v;
        }
        if (t == "FlxPoint") {
            return lua("{x = " + arg(a, 0, "0") + ", y = " + arg(a, 1, "0") + "}");
        }
        if (kPlainNew.count(t)) throw Unsupported{"new " + t + "() has no Lua equivalent"};
        return hold(n);
    }

    Val creation(const std::string& method, const std::vector<HxPtr>& a) {
        std::string tag = storedTag("hxSprite");
        if (method == "create") {
            emitPre("makeLuaSprite(" + tag + ", " + arg(a, 2, "''") + ", " + arg(a, 0, "0") + ", " + arg(a, 1, "0") + ")");
        } else if (method == "createSparrow") {
            emitPre("makeAnimatedLuaSprite(" + tag + ", " + arg(a, 2, "''") + ", " + arg(a, 0, "0") + ", " + arg(a, 1, "0") + ")");
        } else if (method == "createPacker") {
            emitPre("makeAnimatedLuaSprite(" + tag + ", " + arg(a, 2, "''") + ", " + arg(a, 0, "0") + ", " + arg(a, 1, "0") + ", 'packer')");
        } else if (method == "createTextureAtlas") {
            emitPre("makeFlxAnimateSprite(" + tag + ", " + arg(a, 0, "0") + ", " + arg(a, 1, "0") + ", " + arg(a, 2, "''") + ")");
        } else {
            throw Unsupported{"FunkinSprite." + method + "() has no Lua equivalent"};
        }
        return makeTagValue(tag);
    }

    Val call(const HxPtr& n) {
        const HxPtr& callee = n->a;
        const std::vector<HxPtr>& a = n->list;
        if (isLoadedSound(n)) return loadSound(a);
        if (heldCall(n)) return hold(n);
        if (shaderFile(n)) {
            HxPtr made = std::make_shared<HxNode>(*n);
            made->k = HxK::New;
            made->s = callee->a->s;
            return makeShader(made);
        }
        if (callee->k == HxK::Super) return noneVal();
        if (callee->k == HxK::Field && callee->a->k == HxK::Super) {
            if (!self()) return noneVal();
            if (callee->s == "getDeathCameraOffsets") {
                Val v = lua("{0, 0}");
                v.arr = true;
                return v;
            }
            static const std::set<std::string> inherited = {"playAnimation", "dance", "playSingAnimation", "getCurrentAnimation", "isAnimationFinished", "hasAnimation"};
            if (!inherited.count(callee->s)) return noneVal();
            usesSelf_ = true;
            return method(objExpr("hx_self"), callee->s, a, n->line);
        }
        if (callee->k == HxK::Ident) return callIdent(callee->s, a, n->line);
        if (callee->k == HxK::Field) {
            if (callee->a->k == HxK::This) {
                if (methods_.count(callee->s)) return callIdent(callee->s, a, n->line);
                if (kind_ == "stage" || self()) return callIdent(callee->s, a, n->line);
            }
            Val base = ev(callee->a);
            if (!base.dead.empty()) return base;
            if (callee->safe && base.k == VK::Lua && !base.spr && isIdent(base.lua) && base.tagKind.empty() && !base.str && !base.arr && !base.map) {
                Val inner = method(base, callee->s, a, n->line);
                if (inner.call) {
                    Val v = callVal("(" + base.lua + " ~= nil and " + inner.lua + ")");
                    v.guard = base.lua;
                    v.bare = inner.lua;
                    return v;
                }
                return inner;
            }
            return method(base, callee->s, a, n->line);
        }
        Val f = ev(callee);
        return callVal(prefix(f) + "(" + argList(a) + ")");
    }

    Val callIdent(const std::string& name, const std::vector<HxPtr>& a, int line) {
        if (Sym* s = findSym(name)) {
            Val f = symVal(*s);
            if (f.k == VK::Lua) return callVal(prefix(f) + "(" + argList(a) + ")");
        }
        auto fieldFn = fields_.find(name);
        if (fieldFn != fields_.end() && !fieldFn->second.spr) return callVal(fieldFn->second.lua + "(" + argList(a) + ")");
        auto m = methods_.find(name);
        if (m != methods_.end()) {
            std::string code = m->second + "(" + methodArgs(name, a) + ")";
            if (!spriteMethods_.count(name)) return callVal(code);
            counter_++;
            std::string held = "hx_t" + std::to_string(counter_);
            emitPre("local " + held + " = " + code);
            return objExpr(held);
        }
        if (name == "trace") {
            std::string out;
            for (size_t i = 0; i < a.size(); i++) {
                Val v = ev(a[i]);
                if (i) out += " .. ', ' .. ";
                out += v.str ? rd(v, a.size() == 1 ? 0 : P_CAT + 1) : "tostring(" + rd(v) + ")";
            }
            return callVal("debugPrint(" + (out.empty() ? "''" : out) + ")");
        }
        if (kind_ == "stage" && !codename_) {
            Val stage;
            stage.k = VK::Stage;
            static const std::set<std::string> stageMethods = {"getNamedProp", "getBoyfriend", "getDad", "getGirlfriend", "add", "remove", "refresh",
                "addProp", "addBopper", "insert", "getCharacter"};
            if (stageMethods.count(name)) return method(stage, name, a, line);
        }
        static const std::set<std::string> codenameCalls = {"add", "insert", "remove", "disableScript", "close", "lerp", "importScript", "setCameraFollow"};
        if (self() && !(codename_ && codenameCalls.count(name))) {
            usesSelf_ = true;
            return method(objExpr("hx_self"), name, a, line);
        }
        if (codename_) {
            if (name == "add") return addSprite(a, "true");
            if (name == "insert") {
                if (a.size() < 2) throw Unsupported{"insert() needs two arguments"};
                std::vector<HxPtr> rest(a.begin() + 1, a.end());
                return addSprite(rest, "false");
            }
            if (name == "remove") return removeSprite(a, false);
            if (name == "disableScript" || name == "close") return callVal("close()");
            if (name == "lerp" && a.size() == 3) return numVal(useHelper("hx_fpsLerp") + "(" + argList(a) + ")");
            if (name == "importScript" || name == "setCameraFollow") throw Dropped{name + "()"};
        }
        if (kind_ == "module" || kind_ == "song") {
            if (name == "add") return addSprite(a, "true");
        }
        if (codename_ && !self() && !script_.hasClass) {
            if (!kPlayMethods.count(name)) throw Dropped{name + "()"};
            return method(gameRoot(), name, a, line);
        }
        throw Unsupported{name + "() has no Lua equivalent"};
    }

    Val addSprite(const std::vector<HxPtr>& a, const std::string& front) {
        if (a.empty()) throw Unsupported{"add() needs a sprite"};
        Val v = asObj(ev(a[0]));
        if (!v.dead.empty()) throw Dropped{v.dead};
        if (v.k == VK::Lua && !v.str && !v.isNum && !v.arr && !v.map) v = heldRef(v);
        if (v.k != VK::Obj || v.segs.size() != 1) throw Unsupported{"only sprites made by the script can be added from Lua"};
        std::string f = front;
        std::string t = literalTag(v);
        if (!t.empty() && zIndex_.count(t)) f = zIndex_[t];
        if (v.hx) return callVal("addInstance(" + tagExpr(v) + ", " + f + ")");
        return callVal(std::string(v.text ? "addLuaText(" : "addLuaSprite(") + tagExpr(v) + (v.text ? "" : ", " + f) + ")");
    }

    Val heldRef(const Val& v) {
        std::string code = rd(v);
        if (!isIdent(code)) {
            counter_++;
            std::string held = "hx_t" + std::to_string(counter_);
            emitPre("local " + held + " = " + code);
            code = held;
        }
        return objExpr(code);
    }

    Val removeSprite(const std::vector<HxPtr>& a, bool destroy) {
        if (a.empty()) throw Unsupported{"remove() needs a sprite"};
        Val v = asObj(ev(a[0]));
        if (!v.dead.empty()) throw Dropped{v.dead};
        if (v.k == VK::Lua && !v.str && !v.isNum && !v.arr && !v.map) v = heldRef(v);
        if (v.k != VK::Obj || v.segs.size() != 1) throw Unsupported{"only sprites made by the script can be removed from Lua"};
        return callVal(std::string(v.text ? "removeLuaText(" : "removeLuaSprite(") + tagExpr(v) + ", " + (destroy ? "true" : "false") + ")");
    }

    std::string callArgs(const std::vector<HxPtr>& a) {
        std::string out = "{";
        for (size_t i = 0; i < a.size(); i++) {
            if (i) out += ", ";
            Val v = asObj(ev(a[i]));
            out += v.k == VK::Obj && v.segs.size() == 1 ? objArg(v) : rd(v);
        }
        return out + "}";
    }

    Val method(const Val& rawBase, const std::string& name, const std::vector<HxPtr>& a, int line) {
        Val base = asObj(rawBase);
        switch (base.k) {
            case VK::Obj: return objMethod(base, name, a, line);
            case VK::Game: {
                if (base.segs.empty()) {
                    if (name == "enterCutscene") return callVal("setProperty('inCutscene', true)");
                    if (name == "exitCutscene") return callVal("setProperty('inCutscene', false)");
                    if (name == "isCutscene") return lua("getProperty('inCutscene')");
                    if (name == "togglePauseButton") throw Dropped{"PlayState.togglePauseButton()"};
                    if (name == "add") return addSprite(a, "true");
                    if (name == "insert") {
                        if (a.size() < 2) throw Unsupported{"insert() needs two arguments"};
                        std::vector<HxPtr> rest(a.begin() + 1, a.end());
                        return addSprite(rest, "false");
                    }
                    if (name == "remove") return removeSprite(a, false);
                    if (name == "endSong") return callVal("endSong()");
                    if (name == "startVideo") return callVal("startVideo(" + arg(a, 0, "''") + ")");
                    static const std::set<std::string> sliceOnly = {"tweenCameraZoom", "tweenCameraToPosition", "cancelAllCameraTweens", "cancelCameraZoomTween",
                        "cancelCameraFollowTween", "resetCamera", "resetCameraZoom", "tweenCameraToPoint", "syncVocals", "reloadConstructorArgs", "startConversation",
                        "initializeCharacters", "resetCharacters"};
                    if (name == "tweenCameraZoom") return cameraZoom(a);
                    if (name == "resetCamera" || name == "resetCameraZoom") return callVal("setProperty('camGame.zoom', getProperty('defaultCamZoom'))");
                    if (name == "startConversation") return callVal("startDialogue(" + arg(a, 0, "''") + ")");
                    if (sliceOnly.count(name)) throw Dropped{"PlayState." + name + "()"};
                    if (needsHaxe(a)) return haxeCall(base, name, a);
                    return callVal("callMethod(" + luaStr(name) + ", " + callArgs(a) + ")");
                }
                if (needsHaxe(a)) return haxeCall(base, name, a);
                Val full = base;
                full.segs.push_back({true, "." + name});
                return callVal("callMethod(" + pathExpr(full) + ", " + callArgs(a) + ")");
            }
            case VK::Stage: {
                if (name == "getNamedProp" || name == "getSprite") {
                    if (a.empty()) throw Unsupported{"getNamedProp() needs a name"};
                    Val v = ev(a[0]);
                    if (a[0]->k == HxK::Str) return objLit(a[0]->s);
                    return objExpr(rd(v));
                }
                if (name == "getBoyfriend") return objLit("boyfriend");
                if (name == "getDad") return objLit("dad");
                if (name == "getGirlfriend") return objLit("gf");
                if (name == "getCharacter" && !a.empty()) {
                    static const std::map<std::string, std::string> who = {{"bf", "boyfriend"}, {"boyfriend", "boyfriend"}, {"dad", "dad"}, {"gf", "gf"}};
                    auto it = a[0]->k == HxK::Str ? who.find(a[0]->s) : who.end();
                    if (it != who.end()) return objLit(it->second);
                }
                if (name == "add" || name == "addProp" || name == "addBopper") {
                    if (a.size() > 1 && name != "add") {
                        std::string alias = L(a[1]);
                        Val v = asObj(ev(a[0]));
                        if (v.k == VK::Obj && v.segs.size() == 1 && tagExpr(v) != alias)
                            emitPre(haxeRun("setVar(hx_name, LuaUtils.getObjectDirectly(hx_tag));", {{"hx_name", alias}, {"hx_tag", tagExpr(v)}}, {"psychlua.LuaUtils"}));
                    }
                    return addSprite(a, "false");
                }
                if (name == "remove") return removeSprite(a, false);
                if (name == "refresh") {
                    layered_ = true;
                    return callVal(useHelper("hx_refresh") + "()");
                }
                if (name == "getBoyfriendPosition" || name == "getDadPosition" || name == "getGirlfriendPosition") throw Dropped{"stage." + name + "()"};
                throw Unsupported{"stage." + name + "() has no Lua equivalent"};
            }
            case VK::Cls:
                if (needsHaxe(a)) return haxeCall(base, name, a);
                if (base.segs.empty()) return clsCall(base.cls, name, a, line);
                {
                    static const std::set<std::string> deathOnly = {"playDeathQuote", "playBlueBalledSFX", "resetCameraZoom"};
                    if (deathOnly.count(name)) throw Dropped{"GameOverSubState." + name + "()"};
                    Val full = base;
                    full.segs.push_back({true, "." + (name == "playAnimation" ? "playAnim" : name == "startDeathMusic" ? "coolStartDeath" : name)});
                    return callVal("callMethodFromClass(" + luaStr(base.cls) + ", " + pathExpr(full) + ", " + callArgs(a) + ")");
                }
            case VK::Ns: return nsCall(base, name, a, line);
            case VK::Event: return eventCall(base, name, a, line);
            case VK::Lua: return luaMethod(base, name, a, line);
        }
        throw Unsupported{name + "() has no Lua equivalent"};
    }

    Val cameraZoom(const std::vector<HxPtr>& a) {
        std::string zoom = arg(a, 0, "1");
        std::string time = arg(a, 1, "0");
        std::string ease = "'linear'";
        if (a.size() > 3) ease = L(a[3]);
        emitPre("setProperty('defaultCamZoom', " + zoom + ")");
        std::string tag = storedTag("hxTween");
        return callVal("startTween(" + tag + ", 'camGame', {zoom = " + zoom + "}, " + time + ", {ease = " + ease + "})");
    }

    Val haxeCall(const Val& target, const std::string& name, const std::vector<HxPtr>& a) {
        std::vector<std::pair<std::string, std::string>> bring;
        std::set<std::string> imports;
        const std::string signal = target.segs.empty() || !target.segs.back().lit ? "" : target.segs.back().text;
        if (signal == ".onFinish" || signal == ".onFrameChange") {
            if ((name != "add" && name != "addOnce") || a.empty()) throw Dropped{"animation" + signal + "." + name + "()"};
            Val animation = target;
            animation.segs.pop_back();
            std::string left = haxeOf(animation, bring, imports) + (signal == ".onFinish" ? ".finishCallback" : ".callback");
            return callVal(haxeRun(left + " = " + haxeCallback(a[0], bring) + ";", bring, imports));
        }
        std::string code = haxeOf(target, bring, imports) + "." + name + "(";
        for (size_t i = 0; i < a.size(); i++) code += (i ? ", " : "") + haxeArg(a[i], bring, imports);
        return callVal(haxeRun(code + ");", bring, imports));
    }

    Val clsCall(const std::string& cls, const std::string& name, const std::vector<HxPtr>& a, int) {
        if (cls == "backend.Paths" || cls == "funkin.Paths") return pathsCall(name, a);
        std::string last = lastSegment(cls);
        if (last == "HapticUtil") return noneVal();
        if (last == "CoolUtil") {
            if ((name == "fpsLerp" || name == "lerp") && a.size() == 3) return numVal(useHelper("hx_fpsLerp") + "(" + argList(a) + ")");
            if (name == "fpsLerp") throw Unsupported{"CoolUtil.fpsLerp() needs three arguments"};
            if (name == "browserLoad" || name == "openURL") return callVal("callMethodFromClass('backend.CoolUtil', 'browserLoad', {" + argList(a) + "})");
            if (codename_ && (name == "playMenuSFX" || name == "playMusic" || name == "setUnstretchedGraphicSize" || name == "loadAnimatedGraphic" || name == "addBitmap"))
                throw Dropped{"CoolUtil." + name + "()"};
            if (name == "quantize" && a.size() == 2) return numVal("math.floor(" + L(a[0], P_MUL) + " / " + L(a[1], P_MUL + 1) + " + 0.5) * " + L(a[1], P_MUL + 1), P_MUL);
        }
        if (last == "FunkinMemory") {
            if (name == "cacheSound" || name == "cacheMusic") return callVal("precacheSound(" + arg(a, 0, "''") + ")");
            if (name == "cacheTexture" || name == "permanentCacheTexture") return callVal("precacheImage(" + arg(a, 0, "''") + ")");
            return noneVal();
        }
        return callVal("callMethodFromClass(" + luaStr(cls) + ", " + luaStr(name) + ", " + callArgs(a) + ")");
    }

    Val pathsCall(const std::string& name, const std::vector<HxPtr>& a) {
        static const std::set<std::string> keyed = {"image", "sound", "music", "getSparrowAtlas", "getPackerAtlas", "font", "inst", "voices",
            "getAtlas", "animateAtlas", "file", "json", "txt", "xml", "videos", "video", "frag", "vert", "shaderFragment"};
        if (name == "soundRandom" || name == "random") {
            return strVal(arg(a, 0, "''") + " .. getRandomInt(" + arg(a, 1, "0") + ", " + arg(a, 2, "1") + ")", P_CAT);
        }
        if (keyed.count(name)) {
            if (a.empty()) throw Unsupported{"Paths." + name + "() needs a key"};
            Val v = ev(a[0]);
            v.str = true;
            return v;
        }
        throw Unsupported{"Paths." + name + "() has no Lua equivalent"};
    }

    Val nsCall(const Val& base, const std::string& name, const std::vector<HxPtr>& a, int line) {
        const std::string& n = base.cls;
        if (n == "Paths") return pathsCall(name, a);
        if (n == "path") {
            Val v = nsField(base, name, line);
            return v;
        }
        if (n == "controls") {
            if (name == "getDialogueNameFromToken" || name == "getDialogueName") return strVal("'ENTER'");
            throw Dropped{"controls." + name + "()"};
        }
        if (n == "FullScreenScaleMode") throw Dropped{n + "." + name + "()"};
        if (n == "Assets") {
            if (name == "exists") return lua("checkFileExists(" + arg(a, 0, "''") + ")");
            if (name == "getText") return strVal("getTextFromFile(" + arg(a, 0, "''") + ")");
            throw Unsupported{"Assets." + name + "() has no Lua equivalent"};
        }
        if (n == "WindowUtil" && name == "openURL") return callVal("callMethodFromClass('backend.CoolUtil', 'browserLoad', {" + argList(a) + "})");
        if (n == "FlxPoint" && (name == "get" || name == "weak")) return lua("{x = " + arg(a, 0, "0") + ", y = " + arg(a, 1, "0") + "}");
        if (n == "MathUtil") {
            static const std::set<std::string> direct = {"coolLerp", "cameraLerp", "smoothLerp", "smoothLerpDecay", "smoothLerpPrecision"};
            if (direct.count(name)) return numVal(useHelper("hx_" + name) + "(" + argList(a) + ")");
            if (name == "lerp" && a.size() == 3) return numVal(L(a[0], P_ADD) + " + (" + L(a[1]) + " - " + L(a[0], P_ADD + 1) + ") * " + L(a[2], P_MUL + 1), P_ADD);
            if (name == "logBase") return numVal("math.log(" + arg(a, 1, "1") + ") / math.log(" + arg(a, 0, "10") + ")", P_MUL);
            if (name == "exp2") return numVal("2 ^ " + (a.empty() ? "0" : L(a[0], P_POW + 1)), P_POW);
            if (name == "mod") return numVal((a.empty() ? "0" : L(a[0], P_MUL)) + " % math.abs(" + arg(a, 1, "1") + ")", P_MUL);
            if (name == "fract") return numVal((a.empty() ? "0" : L(a[0], P_MUL)) + " % 1", P_MUL);
            throw Unsupported{"MathUtil." + name + "() has no Lua equivalent"};
        }
        if (n == "Math") {
            static const std::set<std::string> direct = {"floor", "ceil", "abs", "sqrt", "sin", "cos", "tan", "asin", "acos", "atan", "exp", "log",
                "max", "min"};
            if (direct.count(name)) return numVal("math." + name + "(" + argList(a) + ")");
            if (name == "pow") return numVal(arg(a, 0, "0") + " ^ " + arg(a, 1, "1"), P_POW);
            if (name == "round" || name == "fround") return numVal("math.floor(" + (a.empty() ? "0" : L(a[0], P_ADD)) + " + 0.5)");
            if (name == "ffloor") return numVal("math.floor(" + argList(a) + ")");
            if (name == "fceil") return numVal("math.ceil(" + argList(a) + ")");
            if (name == "random") return numVal("math.random()");
            if (name == "atan2") return numVal("math.atan2(" + argList(a) + ")");
            if (name == "isNaN") {
                std::string x = arg(a, 0, "0");
                return lua(x + " ~= " + x, P_CMP);
            }
            if (name == "isFinite") {
                std::string x = arg(a, 0, "0");
                return lua("(" + x + " == " + x + " and " + x + " ~= math.huge and " + x + " ~= -math.huge)");
            }
        }
        if (n == "Std") {
            if (name == "int") return numVal(useHelper("hx_int") + "(" + argList(a) + ")");
            if (name == "string") return strVal("tostring(" + argList(a) + ")");
            if (name == "parseFloat") return numVal("tonumber(" + argList(a) + ")");
            if (name == "parseInt") return numVal(useHelper("hx_parseInt") + "(" + argList(a) + ")");
            if ((name == "isOfType" || name == "is") && a.size() == 2 && (a[1]->k == HxK::Ident || a[1]->k == HxK::Field)) return typeCheck(ev(a[0]), a[1]->s);
            if (name == "random") return numVal("getRandomInt(0, " + (a.empty() ? "0" : L(a[0], P_ADD)) + " - 1)");
            if (name == "downcast" || name == "instance") return ev(a.at(0));
        }
        if (n == "StringTools") {
            static const std::map<std::string, std::string> helpers = {{"startsWith", "hx_startsWith"}, {"endsWith", "hx_endsWith"},
                {"replace", "hx_replace"}, {"trim", "hx_trim"}, {"ltrim", "hx_ltrim"}, {"rtrim", "hx_rtrim"}, {"lpad", "hx_lpad"},
                {"rpad", "hx_rpad"}, {"contains", "hx_contains"}};
            auto h = helpers.find(name);
            if (h != helpers.end()) {
                Val v = lua(useHelper(h->second) + "(" + argList(a) + ")");
                v.str = name != "startsWith" && name != "endsWith" && name != "contains";
                return v;
            }
            if (name == "hex") return strVal("string.format('%X', " + arg(a, 0, "0") + ")");
            if (name == "isSpace") return lua("string.match(string.sub(" + arg(a, 0, "''") + ", " + arg(a, 1, "0") + " + 1, " + arg(a, 1, "0") + " + 1), '%s') ~= nil", P_CMP);
        }
        if (n == "FlxMath") {
            if (name == "lerp") {
                std::string x = arg(a, 0, "0");
                return numVal(L(a.at(0), P_ADD) + " + (" + arg(a, 1, "0") + " - " + L(a.at(0), P_ADD + 1) + ") * " + (a.size() > 2 ? L(a[2], P_MUL + 1) : "1"), P_ADD);
            }
            if (name == "bound") return numVal(useHelper("hx_bound") + "(" + argList(a) + ")");
            if (name == "roundDecimal") return numVal(useHelper("hx_roundDecimal") + "(" + argList(a) + ")");
            if (name == "remapToRange") return numVal(useHelper("hx_remap") + "(" + argList(a) + ")");
            if (name == "maxInt") return numVal("math.max(" + argList(a) + ")");
            if (name == "minInt") return numVal("math.min(" + argList(a) + ")");
            if (name == "isEven") return lua(L(a.at(0), P_MUL) + " % 2 == 0", P_CMP);
            if (name == "isOdd") return lua(L(a.at(0), P_MUL) + " % 2 ~= 0", P_CMP);
            if (name == "fastSin") return numVal("math.sin(" + argList(a) + ")");
            if (name == "fastCos") return numVal("math.cos(" + argList(a) + ")");
            if (name == "inBounds") {
                std::string x = a.empty() ? "0" : L(a[0], P_CMP + 1);
                std::string out;
                if (a.size() > 1 && a[1]->k != HxK::Null) out = x + " >= " + L(a[1], P_CMP + 1);
                if (a.size() > 2 && a[2]->k != HxK::Null) out += (out.empty() ? "" : " and ") + x + " <= " + L(a[2], P_CMP + 1);
                return lua(out.empty() ? "true" : out, P_AND);
            }
            if (name == "wrap" && a.size() == 3) return numVal("(" + L(a[0], P_ADD) + " - " + L(a[1], P_ADD + 1) + ") % (" + L(a[2], P_ADD) + " - " + L(a[1], P_ADD + 1) + " + 1) + " + L(a[1], P_ADD + 1), P_ADD);
            if (name == "equal") return lua("math.abs(" + (a.empty() ? "0" : L(a[0], P_ADD)) + " - " + (a.size() > 1 ? L(a[1], P_ADD + 1) : "0") + ") < 0.0000001", P_CMP);
            if (name == "vectorLength") return numVal("math.sqrt((" + arg(a, 0, "0") + ") ^ 2 + (" + arg(a, 1, "0") + ") ^ 2)");
            if (name == "signOf") return numVal("(" + arg(a, 0, "0") + " < 0 and -1 or 1)");
        }
        if (n == "random") {
            if (name == "int") return numVal("getRandomInt(" + arg(a, 0, "0") + ", " + arg(a, 1, "2147483647") + ")");
            if (name == "float") return numVal("getRandomFloat(" + arg(a, 0, "0") + ", " + arg(a, 1, "1") + ")");
            if (name == "bool") return lua("getRandomBool(" + arg(a, 0, "50") + ")");
            if (name == "sign") return numVal("(getRandomBool(" + arg(a, 0, "50") + ") and 1 or -1)");
            if (name == "getObject") {
                std::string arr = a.empty() ? "{}" : prefix(ev(a[0]));
                Val v = lua(arr + "[getRandomInt(1, #" + arr + ")]");
                Val src = a.empty() ? Val() : ev(a[0]);
                v.spr = src.sprArr;
                return v;
            }
        }
        if (n == "FlxColor") {
            if (name == "fromRGB") return numVal(useHelper("hx_rgb") + "(" + argList(a) + ")");
            if (name == "fromString") {
                if (!a.empty() && a[0]->k == HxK::Str) {
                    Val v = stringVal(a[0]);
                    if (!v.hex.empty()) {
                        Val c = numVal("getColorFromHex(" + luaStr(v.hex) + ")");
                        c.hex = v.hex;
                        return c;
                    }
                }
                return numVal("getColorFromHex(" + arg(a, 0, "''") + ")");
            }
            if (name == "fromInt") return ev(a.at(0));
            if (name == "fromRGBFloat") return numVal(useHelper("hx_rgb") + "((" + arg(a, 0, "0") + ") * 255, (" + arg(a, 1, "0") + ") * 255, (" + arg(a, 2, "0") + ") * 255)");
            if (name == "fromHSB" || name == "fromHSL" || name == "fromCMYK" || name == "interpolate") return numVal(rd(haxeCall(clsVal("FlxColor"), name, a)));
        }
        if (n == "FlxEase") return numVal("callMethodFromClass('flixel.tweens.FlxEase', " + luaStr(name) + ", {" + argList(a) + "})");
        if (n == "FunkinSprite") return creation(name, a);
        if (n == "FlxTween") return tween(name, a, line);
        if (n == "FlxTimer") {
            if (name == "wait" || name == "loop") {
                std::string tag = storedTag("hxTimer");
                startTimer(tag, a.size() > 0 ? a[0] : nullptr, a.size() > 1 ? a[1] : nullptr, name == "loop" && a.size() > 2 ? a[2] : nullptr, line);
                Val v = lua(tag);
                v.tagKind = "timer";
                return v;
            }
        }
        if (n == "sound") {
            if (name == "play") {
                if (a.size() > 5 && a[5]->k != HxK::Null) return finishedSound(a, a[1], a[5]);
                return playSound(a, a.size() > 1 ? a[1] : nullptr, a.size() > 2 && a[2]->k != HxK::False ? a[2] : nullptr);
            }
            if (name == "playMusic") return callVal("playMusic(" + arg(a, 0, "''") + ", " + arg(a, 1, "1") + ", " + arg(a, 2, "true") + ")");
            Val v = clsVal("flixel.FlxG");
            v.segs.push_back({true, ".sound"});
            return callVal("callMethodFromClass('flixel.FlxG', " + luaStr("sound." + name) + ", " + callArgs(a) + ")");
        }
        if (n == "FunkinSound" || n == "FlxSound") {
            if ((name == "playOnce" || name == "playSoundOnce") && a.size() > 1 && a[1]->k == HxK::ObjLit) {
                HxPtr volume;
                HxPtr done;
                for (size_t i = 0; i < a[1]->keys.size(); i++) {
                    if (a[1]->keys[i] == "volume") volume = a[1]->list[i];
                    if (a[1]->keys[i] == "onComplete" && a[1]->list[i]->k != HxK::Null) done = a[1]->list[i];
                }
                return finishedSound(a, volume, done);
            }
            if (name == "playOnce" || name == "playSoundOnce") return finishedSound(a, a.size() > 1 ? a[1] : nullptr, a.size() > 2 && a[2]->k != HxK::Null ? a[2] : nullptr);
            if (name == "load" && a.size() > 4 && a[4]->k == HxK::True) return playSound(a, a.size() > 1 ? a[1] : nullptr, a.size() > 2 ? a[2] : nullptr);
            if (name == "playMusic") return callVal("playMusic(" + arg(a, 0, "''") + ", 1, true)");
        }
        if (n == "VideoCutscene" && name == "play") return callVal("startVideo(" + arg(a, 0, "''") + ")");
        if (n == "PlayState" || n == "conductor" || n == "Conductor" || n == "FlxG" || n == "prefs") {
            std::string cls = n == "PlayState" ? "states.PlayState" : n == "FlxG" ? "flixel.FlxG" : n == "prefs" ? "backend.ClientPrefs" : "backend.Conductor";
            return callVal("callMethodFromClass(" + luaStr(cls) + ", " + luaStr(name) + ", " + callArgs(a) + ")");
        }
        if (n == "cnestage" && name == "getSprite" && !a.empty()) {
            if (a[0]->k == HxK::Str) return objLit(a[0]->s);
            return objExpr(L(a[0]));
        }
        if (n == "timerParam") {
            size_t bar = base.path.find('|');
            std::string tag = base.path.substr(0, bar);
            if (name == "cancel") return callVal("cancelTimer(" + tag + ")");
        }
        if (n == "tweenParam") {
            if (name == "cancel" || name == "destroy") return callVal(useHelper("hx_cancelTween") + "(" + base.lua + ")");
        }
        if (n == "timerParam" && name == "reset") {
            size_t bar = base.path.find('|');
            return callVal("runTimer(" + base.path.substr(0, bar) + ", " + arg(a, 0, "1") + ")");
        }
        if (n == "Save") return deadVal("Save");
        if (n == "Reflect") {
            if ((name == "field" || name == "getProperty") && a.size() == 2) {
                Val obj = ev(a[0]);
                if (obj.k == VK::Ns && obj.cls == "FlxEase") return strVal(L(a[1]));
                Val held = asObj(obj);
                if (a[1]->k != HxK::Str && held.k == VK::Obj) {
                    Val v = held;
                    v.segs.push_back({true, "."});
                    v.segs.push_back({false, L(a[1])});
                    return v;
                }
                if (a[1]->k == HxK::Str) return field(obj, a[1]->s, line);
            }
            if (name == "setField" && a.size() == 3 && a[1]->k == HxK::Str) {
                Out o;
                HxPtr target = std::make_shared<HxNode>();
                target->k = HxK::Field;
                target->a = a[0];
                target->s = a[1]->s;
                target->line = line;
                assignTo(target, "=", ev(a[2]), o);
                for (size_t i = 0; i + 1 < o.lines.size(); i++) emitPre(o.lines[i]);
                return callVal(o.lines.empty() ? "" : o.lines.back());
            }
        }
        if (n == "song") throw Dropped{"song." + name + "()"};
        throw Unsupported{n + "." + name + "() has no Lua equivalent"};
    }

    Val playSound(const std::vector<HxPtr>& a, const HxPtr& volume, const HxPtr& loop) {
        std::string key = arg(a, 0, "''");
        std::string vol = volume ? L(volume) : "1";
        std::string out = "playSound(" + key + ", " + vol;
        std::string tag;
        if (!wantTag_.empty()) {
            tag = storedTag("hxSound");
            out += ", " + tag;
        } else if (loop) {
            out += ", nil";
        }
        if (loop) out += ", " + L(loop);
        out += ")";
        if (!tag.empty()) {
            emitPre(out);
            Val v = lua(tag);
            v.tagKind = "sound";
            return v;
        }
        return callVal(out);
    }

    Val finishedSound(const std::vector<HxPtr>& a, const HxPtr& volume, const HxPtr& done) {
        if (!done) return playSound(a, volume, nullptr);
        std::string tag = storedTag("hxSound");
        std::string fn = callbackFunction(done, "");
        sounds_ = true;
        emitPre("hx_sounds[" + tag + "] = " + fn);
        emitPre("playSound(" + arg(a, 0, "''") + ", " + (volume ? L(volume) : "1") + ", " + tag + ")");
        Val v = lua(tag);
        v.tagKind = "sound";
        return v;
    }

    Val loadSound(const std::vector<HxPtr>& a) {
        if (a.empty()) throw Unsupported{"a sound needs a path"};
        std::string volume = "1";
        std::string loop = "false";
        std::string play = "false";
        HxPtr done;
        if (a.size() > 1 && a[1]->k == HxK::ObjLit) {
            for (size_t i = 0; i < a[1]->keys.size(); i++) {
                const std::string& key = a[1]->keys[i];
                if (key == "volume") volume = L(a[1]->list[i]);
                if (key == "looped" || key == "loop") loop = L(a[1]->list[i]);
                if (key == "autoPlay") play = L(a[1]->list[i]);
                if (key == "onComplete" && a[1]->list[i]->k != HxK::Null) done = a[1]->list[i];
            }
        } else {
            if (a.size() > 1) volume = L(a[1]);
            if (a.size() > 2) loop = L(a[2]);
            if (a.size() > 4 && a[4]->k == HxK::True) play = "true";
            if (a.size() > 5 && a[5]->k != HxK::Null) done = a[5];
        }
        std::string key = L(a[0]);
        std::vector<std::pair<std::string, std::string>> bring;
        std::string wanted = wantTag_;
        wantTag_.clear();
        std::string callback = done ? haxeCallback(done, bring) : "";
        wantTag_ = wanted;
        std::string tag = storedTag("hxSound");
        std::string name = quoted(tag) ? haxeQuote(tag.substr(1, tag.size() - 2)) : "hx_tag";
        bring.push_back({"hx_key", key});
        bring.push_back({"hx_volume", volume});
        bring.push_back({"hx_loop", loop});
        if (name == "hx_tag") bring.push_back({"hx_tag", tag});
        std::string code = "var snd = setVar(" + name + ", FlxG.sound.load(Paths.sound(hx_key), hx_volume, hx_loop));";
        if (!callback.empty()) code += "\nsnd.onComplete = " + callback + ";";
        if (play == "true") code += "\nsnd.play();";
        emitPre(haxeRun(code, bring, {}));
        Val v = makeTagValue(tag);
        v.hx = true;
        return v;
    }

    std::string haxeCallback(const HxPtr& value, std::vector<std::pair<std::string, std::string>>& bring) {
        if (value->k == HxK::Func) return bridged(value, bring);
        if (isMethodRef(value)) return bridgedMethod(value->s);
        throw Unsupported{"this callback has no Lua equivalent"};
    }

    struct TweenCalls {
        std::string options;
        std::string done;
        std::string update;
        std::string start;
    };

    TweenCalls tweenOptions(const HxPtr& options, const std::string& tag) {
        TweenCalls out;
        if (!options || options->k == HxK::Null) return out;
        if (options->k != HxK::ObjLit) throw Unsupported{"tween options must be written inline to convert"};
        for (size_t i = 0; i < options->keys.size(); i++) {
            const std::string& key = options->keys[i];
            const HxPtr& value = options->list[i];
            if (key == "onComplete" || key == "onUpdate" || key == "onStart") {
                if (value->k == HxK::Null) continue;
                (key == "onComplete" ? out.done : key == "onUpdate" ? out.update : out.start) = callbackFunction(value, tag);
                continue;
            }
            if (value->k == HxK::Null) continue;
            if (!out.options.empty()) out.options += ", ";
            out.options += key + " = " + L(value);
        }
        return out;
    }

    void tweenHooks(TweenCalls& calls, const std::string& tag) {
        auto hook = [&](const std::string& fn, bool& used, const std::string& table, const std::string& key, const std::string& name) {
            if (fn.empty()) return;
            used = true;
            emitPre(table + "[" + tag + "] = " + fn);
            if (!calls.options.empty()) calls.options += ", ";
            calls.options += key + " = '" + name + "_" + uniq_ + "'";
        };
        hook(calls.start, tweenStarts_, "hx_tweenStarts", "onStart", "hxTweenStart");
        hook(calls.update, tweenUpdates_, "hx_tweenUpdates", "onUpdate", "hxTweenUpdate");
        hook(calls.done, tweens_, "hx_tweens", "onComplete", "hxTweenDone");
    }

    std::string callbackFunction(const HxPtr& value, const std::string& tag) {
        if (value->k == HxK::Func) {
            std::vector<HxParam> none;
            Sym param;
            if (!value->params.empty()) {
                param.kind = "tweenParam";
                param.lua = tag.empty() ? "nil" : tag;
            }
            return function(none, value->b, value->params.empty() ? std::map<std::string, Sym>() : std::map<std::string, Sym>{{value->params[0].name, param}});
        }
        Val f = ev(value);
        return "function() " + prefix(f) + "() end";
    }

    std::string tweenTarget(const Val& raw) {
        Val v = asObj(raw);
        if (!v.dead.empty()) throw Dropped{v.dead};
        if (v.k == VK::Obj || (v.k == VK::Game && !v.segs.empty())) return pathExpr(v);
        if (v.k == VK::Game) return "";
        if (v.k == VK::Lua && !v.str && !v.isNum && !v.arr && !v.map && v.tagKind.empty()) return rd(v);
        throw Unsupported{"only sprites, cameras and characters can be tweened from Lua"};
    }

    Val tweenVal(const std::string& tag) {
        Val v = lua(tag);
        v.tagKind = "tween";
        return v;
    }

    static std::string optionTable(const std::string& options) { return options.empty() ? "" : ", {" + options + "}"; }

    Val numTween(const std::vector<HxPtr>& a) {
        if (a.size() < 3) throw Unsupported{"FlxTween.num() needs two values and a duration"};
        std::string tag = storedTag("hxTween");
        TweenCalls calls = tweenOptions(a.size() > 3 ? a[3] : nullptr, tag);
        std::string fn = "nil";
        if (a.size() > 4 && a[4]->k != HxK::Null) {
            if (a[4]->k == HxK::Func) fn = function(a[4]->params, a[4]->b, {});
            else fn = rd(ev(a[4]));
        }
        if (!calls.done.empty()) {
            tweens_ = true;
            emitPre("hx_tweens[" + tag + "] = " + calls.done);
            calls.options += (calls.options.empty() ? "" : ", ") + std::string("onComplete = 'hxTweenDone_") + uniq_ + "'";
        }
        if (!calls.update.empty()) throw Unsupported{"FlxTween.num() with onUpdate has no Lua equivalent"};
        numTweens_ = true;
        tweenUpdates_ = true;
        emitPre("hx_numTween(" + tag + ", " + L(a[0]) + ", " + L(a[1]) + ", " + L(a[2]) + ", {" + calls.options + "}, " + fn + ")");
        return tweenVal(tag);
    }

    Val shaderTween(const Val& shader, const std::vector<HxPtr>& a) {
        std::string tag = storedTag("hxTween");
        TweenCalls calls = tweenOptions(a.size() > 3 ? a[3] : nullptr, tag);
        if (!calls.update.empty()) throw Unsupported{"onUpdate in a shader tween has no Lua equivalent"};
        std::string target = tagExpr(shader);
        numTweens_ = true;
        shaderTweens_ = true;
        tweenUpdates_ = true;
        std::string values;
        for (size_t i = 0; i < a[1]->keys.size(); i++) values += (i ? ", " : "") + a[1]->keys[i] + " = " + L(a[1]->list[i]);
        if (!calls.done.empty()) {
            tweens_ = true;
            emitPre("hx_tweens[" + tag + "] = " + calls.done);
        }
        emitPre("hx_shaderTween(" + tag + ", " + target + ", {" + values + "}, " + L(a[2]) + ", {" + calls.options + "})");
        return tweenVal(tag);
    }

    Val tween(const std::string& name, const std::vector<HxPtr>& a, int) {
        if (name == "cancelTweensOf") {
            if (a.empty()) throw Unsupported{"FlxTween.cancelTweensOf() needs a target"};
            Val v = asObj(ev(a[0]));
            if (!v.dead.empty()) throw Dropped{v.dead};
            if (v.shader && v.segs.size() == 1) {
                shaderTweens_ = numTweens_ = tweenUpdates_ = true;
                return callVal("hx_cancelShaderTweens(" + tagExpr(v) + ")");
            }
            if (v.k == VK::Lua && !v.str && !v.isNum && !v.arr) v = heldRef(v);
            std::string target = v.k == VK::Game && v.segs.empty() ? "" : objArg(v);
            if (target.empty()) throw Unsupported{"tweens of PlayState can't be cancelled from Lua"};
            return callVal("callMethodFromClass('flixel.tweens.FlxTween', 'cancelTweensOf', {" + target + (a.size() > 1 ? ", " + L(a[1]) : "") + "})");
        }
        if (name == "num") return numTween(a);
        if (name == "tween") {
            if (a.size() < 3) throw Unsupported{"FlxTween.tween() needs a target, values and a duration"};
            Val targetVal = ev(a[0]);
            Val object = asObj(targetVal);
            if (a[1]->k != HxK::ObjLit) throw Unsupported{"tween values must be written inline to convert"};
            if (object.shader && object.segs.size() == 1) return shaderTween(object, a);
            std::string target = tweenTarget(targetVal);
            std::string values;
            for (size_t i = 0; i < a[1]->keys.size(); i++) {
                std::string key = a[1]->keys[i];
                std::string value = L(a[1]->list[i]);
                if (target.empty()) {
                    Val prop = gameField(gameRoot(), key);
                    if (prop.k != VK::Game || prop.segs.size() != 1) throw Unsupported{"tweening PlayState." + key + " has no Lua equivalent"};
                    key = prop.segs[0].text;
                }
                if (!values.empty()) values += ", ";
                bool plain = isIdent(key) && !kLuaKeywords.count(key);
                values += (plain ? key : "[" + luaStr(key) + "]") + " = " + value;
            }
            if (target.empty()) target = "'game'";
            std::string tag = storedTag("hxTween");
            TweenCalls calls = tweenOptions(a.size() > 3 ? a[3] : nullptr, tag);
            tweenHooks(calls, tag);
            emitPre("startTween(" + tag + ", " + target + ", {" + values + "}, " + L(a[2]) + optionTable(calls.options) + ")");
            return tweenVal(tag);
        }
        if (name == "color") {
            if (a.size() < 4) throw Unsupported{"FlxTween.color() needs a target, duration and two colors"};
            if (a[0]->k == HxK::Null) throw Unsupported{"FlxTween.color() without a target has no Lua equivalent"};
            Val targetObj = asObj(ev(a[0]));
            std::string target = tweenTarget(targetObj);
            std::string tag = storedTag("hxTween");
            std::string done;
            std::string ease = "'linear'";
            if (a.size() > 4 && a[4]->k != HxK::Null) {
                if (a[4]->k != HxK::ObjLit) throw Unsupported{"tween options must be written inline to convert"};
                for (size_t i = 0; i < a[4]->keys.size(); i++) {
                    if (a[4]->keys[i] == "ease") ease = L(a[4]->list[i]);
                    if (a[4]->keys[i] == "onComplete" && a[4]->list[i]->k != HxK::Null) done = callbackFunction(a[4]->list[i], tag);
                }
            }
            if (!done.empty()) {
                tweens_ = true;
                tweenEvents_ = true;
                emitPre("hx_tweens[" + tag + "] = " + done);
            }
            emitPre("setProperty(" + (targetObj.k == VK::Obj ? joinPath(targetObj, ".color") : target + " .. '.color'") + ", " + colorNumber(a[2]) + ")");
            emitPre("doTweenColor(" + tag + ", " + target + ", " + colorHex(a[3]) + ", " + L(a[1]) + ", " + ease + ")");
            return tweenVal(tag);
        }
        if (name == "angle") {
            if (a.size() < 4) throw Unsupported{"FlxTween.angle() needs a target, two angles and a duration"};
            Val targetObj = asObj(ev(a[0]));
            std::string target = tweenTarget(targetObj);
            std::string tag = storedTag("hxTween");
            TweenCalls calls = tweenOptions(a.size() > 4 ? a[4] : nullptr, tag);
            tweenHooks(calls, tag);
            emitPre("setProperty(" + (targetObj.k == VK::Obj ? joinPath(targetObj, ".angle") : target + " .. '.angle'") + ", " + L(a[1]) + ")");
            emitPre("startTween(" + tag + ", " + target + ", {angle = " + L(a[2]) + "}, " + L(a[3]) + optionTable(calls.options) + ")");
            return tweenVal(tag);
        }
        if (name == "shake" && a.size() >= 3) {
            return callVal("callMethodFromClass('flixel.tweens.FlxTween', 'shake', {" + objArg(asObj(ev(a[0]))) + ", " + L(a[1]) + ", " + L(a[2]) + "})");
        }
        std::vector<std::pair<std::string, std::string>> bring;
        std::set<std::string> imports;
        std::string tag = storedTag("hxTween");
        std::string code = "FlxTween." + name + "(";
        for (size_t i = 0; i < a.size(); i++) code += (i ? ", " : "") + haxeArg(a[i], bring, imports);
        std::string id = quoted(tag) ? haxeQuote(tag.substr(1, tag.size() - 2)) : "hx_tag";
        if (id == "hx_tag") bring.push_back({"hx_tag", tag});
        emitPre(haxeRun("setVar(" + id + ", " + code + "));", bring, imports));
        return tweenVal(tag);
    }

    void startTimer(const std::string& tag, const HxPtr& time, const HxPtr& fn, const HxPtr& loops, int) {
        if (fn && fn->k != HxK::Null) {
            timers_ = true;
            std::string body;
            if (fn->k == HxK::Func) {
                std::map<std::string, Sym> bind;
                std::string p = fn->params.empty() ? "tmr" : fn->params[0].name;
                std::string base = sanitize(p);
                std::string lt = base + "Tag";
                std::string ll = base + "Loops";
                std::string lf = base + "Left";
                if (!fn->params.empty()) {
                    Sym s;
                    if (fn->params[0].type == "Int") {
                        s.lua = "(" + ll + " - " + lf + ")";
                    } else {
                        s.kind = "timerParam";
                        s.extra = lt + "|" + ll + "|" + lf;
                    }
                    bind[fn->params[0].name] = s;
                }
                std::vector<HxParam> params(3);
                params[0].name = lt;
                params[1].name = ll;
                params[2].name = lf;
                body = function(params, fn->b, bind, true);
            } else {
                body = "function() " + prefix(ev(fn)) + "() end";
            }
            emitPre("hx_timers[" + tag + "] = " + body);
        }
        emitPre("runTimer(" + tag + ", " + (time ? L(time) : "1") + ", " + (loops ? L(loops) : "1") + ")");
    }

    Val objMethod(const Val& v, const std::string& name, const std::vector<HxPtr>& a, int line) {
        if (v.shader && v.segs.size() == 1) {
            if ((name == "setFloat" || name == "setInt" || name == "setBool" || name == "setFloatArray" || name == "setIntArray" || name == "setBoolArray" ||
                 name == "getFloat" || name == "getInt" || name == "getBool" || name == "getFloatArray"))
                return callVal("callMethod(" + member(tagExpr(v), name) + ", {" + argList(a) + "})");
        }
        if (needsHaxe(a) && name != "loadGraphic") return haxeCall(v, name, a);
        if (!v.segs.empty() && v.segs.back().lit && (v.segs.back().text == ".onFinish" || v.segs.back().text == ".onFrameChange")) return haxeCall(v, name, a);
        Val head = v;
        head.segs.resize(1);
        std::string tag = tagExpr(head);
        bool direct = v.segs.size() == 1;
        std::string cam = cameraName(v);
        if (direct && !cam.empty()) {
            if (name == "flash") return callVal("cameraFlash(" + luaStr(cam) + ", " + (a.empty() ? "'FFFFFF'" : colorHex(a[0])) + ", " + arg(a, 1, "1") + ", " + arg(a, 3, "false") + ")");
            if (name == "shake") return callVal("cameraShake(" + luaStr(cam) + ", " + arg(a, 0, "0.05") + ", " + arg(a, 1, "0.5") + ")");
            if (name == "fade") return callVal("cameraFade(" + luaStr(cam) + ", " + (a.empty() ? "'000000'" : colorHex(a[0])) + ", " + arg(a, 1, "1") + ", true" + (a.size() > 2 && L(a[2]) != "false" ? ", " + L(a[2]) : "") + ")");
        }
        if (direct) {
            if (name == "loadGraphic") {
                emitPre("loadGraphic(" + tag + ", " + arg(a, 0, "''") + (a.size() > 2 ? ", " + L(a[2]) + ", " + arg(a, 3, "0") : "") + ")");
                return v;
            }
            if (name == "loadTexture") {
                emitPre("loadGraphic(" + tag + ", " + arg(a, 0, "''") + ")");
                return v;
            }
            if (name == "playSingAnimation") {
                std::string sing = useHelper("hx_sing") + "(" + argList(a) + ")";
                return callVal("playAnim(" + tag + ", " + sing + ", true)");
            }
            if (name == "getCameraPosition") return lua(useHelper("hx_cameraPoint") + "(" + tag + ")");
            if (name == "getDefaultSymbol" && !literalTag(v).empty()) return strVal("getProperty(" + joinPath(head, ".anim.curSymbol.name") + ")");
            static const std::set<std::string> atlasOnly = {"getDefaultSymbol", "getFramesWithKeyword", "getSymbol", "getFirstElement", "scaleElement"};
            if (atlasOnly.count(name)) throw Dropped{"sprite." + name + "()"};
            if ((name == "addShader" || name == "removeShader") && a.size() >= 1 && codename_) {
                Val shader = asObj(ev(a[0]));
                if (shader.k != VK::Obj) throw Unsupported{"this shader can't be reached from Lua"};
                std::vector<std::pair<std::string, std::string>> bring;
                std::set<std::string> imports;
                std::string camera = haxeOf(v, bring, imports);
                std::string held = haxeOf(shader, bring, imports);
                std::string body = "var cam = " + camera + "; var shader = " + held + "; var list = cam.filters != null ? cam.filters : []; ";
                if (name == "addShader") body += "list.push(new ShaderFilter(shader)); cam.filters = list;";
                else body += "cam.filters = list.filter(function(f) return f.shader != shader);";
                return callVal(haxeRun(body, bring, imports));
            }
            if (codename_ && name == "makeSolid") {
                emitPre("makeGraphic(" + tag + ", " + arg(a, 0, "1") + ", " + arg(a, 1, "1") + ", " + (a.size() > 2 ? colorHex(a[2]) : "'FFFFFF'") + ")");
                return v;
            }
            if (codename_ && name == "loadSprite") {
                emitPre("loadFrames(" + tag + ", " + arg(a, 0, "''") + ")");
                return v;
            }
            if (codename_ && name == "addAnim") {
                bool picked = a.size() > 5 && a[5]->k != HxK::Null;
                std::string loop = a.size() > 3 && a[3]->k != HxK::Null ? L(a[3]) : "false";
                std::string fps = arg(a, 2, "24");
                std::string id = arg(a, 0, "''");
                if (picked) emitPre("addAnimationByIndices(" + tag + ", " + id + ", " + arg(a, 1, "''") + ", " + L(a[5]) + ", " + fps + ", " + loop + ")");
                std::string plain = "addAnimationByPrefix(" + tag + ", " + id + ", " + arg(a, 1, "''") + ", " + fps + ", " + loop + ")";
                std::string x = arg(a, 6, "0");
                std::string y = arg(a, 7, "0");
                if (x == "0" && y == "0") return picked ? noneVal() : callVal(plain);
                if (!picked) emitPre(plain);
                return callVal("addOffset(" + tag + ", " + id + ", " + x + ", " + y + ")");
            }
            if (name == "loadSparrow" || name == "loadPacker") {
                emitPre("loadFrames(" + tag + ", " + arg(a, 0, "''") + (name == "loadPacker" ? ", 'packer'" : ", 'sparrow'") + ")");
                return v;
            }
            if (name == "loadTextureAtlas") {
                emitPre("makeFlxAnimateSprite(" + tag + ", getProperty(" + joinPath(head, ".x") + "), getProperty(" + joinPath(head, ".y") + "), " + arg(a, 0, "''") + ")");
                return v;
            }
            if (name == "makeGraphic" || name == "makeSolidColor") {
                emitPre("makeGraphic(" + tag + ", " + arg(a, 0, "1") + ", " + arg(a, 1, "1") + ", " + (a.size() > 2 ? colorHex(a[2]) : "'FFFFFF'") + ")");
                return v;
            }
            if (name == "screenCenter") {
                emitPre("screenCenter(" + tag + (a.empty() ? "" : ", " + L(a[0])) + ")");
                return v;
            }
            if (name == "setGraphicSize") return callVal("setGraphicSize(" + tag + ", " + arg(a, 0, "0") + ", " + arg(a, 1, "0") + ", false)");
            if (name == "updateHitbox") return callVal("updateHitbox(" + tag + ")");
            if (name == "setPosition") {
                if (a.size() > 1) emitPre("setProperty(" + joinPath(head, ".x") + ", " + L(a[0]) + ")");
                return callVal("setProperty(" + (a.size() > 1 ? joinPath(head, ".y") + ", " + L(a[1]) : joinPath(head, ".x") + ", " + arg(a, 0, "0")) + ")");
            }
            if (name == "playAnimation" || name == "playAnim") return callVal("playAnim(" + tag + ", " + arg(a, 0, "''") + ", " + arg(a, 1, "false") + ")");
            if (name == "dance") {
                std::string t = literalTag(v);
                if (t == "boyfriend" || t == "dad" || t == "gf" || t.empty()) return callVal("characterDance(" + tag + ")");
            }
            if (name == "getAnimName") return strVal("getProperty(" + joinPath(head, ".animation.curAnim.name") + ")");
            if (name == "isAnimFinished") return lua("getProperty(" + joinPath(head, ".animation.curAnim.finished") + ")");
            if (name == "hasAnimation" || name == "hasAnim") return lua("callMethod(" + joinPath(head, ".animation.exists") + ", {" + arg(a, 0, "''") + "})");
            if (name == "applyStageMatrix" || name == "initVars" || name == "setAnimationOffsets") throw Dropped{"FunkinSprite." + name + "()"};
            if (name == "getMidpoint" || name == "getGraphicMidpoint") {
                std::string kind = name == "getMidpoint" ? "getMidpoint" : "getGraphicMidpoint";
                return lua("{x = " + kind + "X(" + tag + "), y = " + kind + "Y(" + tag + ")}");
            }
            if (name == "getCurrentAnimation") return strVal("getProperty(" + joinPath(head, ".animation.curAnim.name") + ")");
            if (name == "isAnimationFinished") return lua("getProperty(" + joinPath(head, ".animation.curAnim.finished") + ")");
            if (name == "destroy") return callVal(std::string(v.text ? "removeLuaText(" : "removeLuaSprite(") + tag + ", true)");
            if (name == "addOffset") return callVal("addOffset(" + tag + ", " + argList(a) + ")");
            if (name == "loadFrames") return callVal("loadFrames(" + tag + ", " + arg(a, 0, "''") + ")");
            if (name == "setFormat") {
                if (a.size() > 0 && a[0]->k != HxK::Null) emitPre("setTextFont(" + tag + ", " + L(a[0]) + ")");
                if (a.size() > 2) emitPre("setTextColor(" + tag + ", " + colorHex(a[2]) + ")");
                if (a.size() > 3) emitPre("setTextAlignment(" + tag + ", " + L(a[3]) + ")");
                if (a.size() > 5) emitPre("setTextBorder(" + tag + ", 1, " + colorHex(a[5]) + ")");
                return callVal("setTextSize(" + tag + ", " + arg(a, 1, "8") + ")");
            }
        }
        if (subIs(v, ".animation")) {
            if (name == "play") return callVal("playAnim(" + tag + ", " + arg(a, 0, "''") + ", " + arg(a, 1, "false") + (a.size() > 2 ? ", " + L(a[2]) + ", " + arg(a, 3, "0") : "") + ")");
            if (name == "addByPrefix") return callVal("addAnimationByPrefix(" + tag + ", " + arg(a, 0, "''") + ", " + arg(a, 1, "''") + ", " + arg(a, 2, "24") + ", " + arg(a, 3, "true") + ")");
            if (name == "addByIndices") {
                std::string indices = "{}";
                if (a.size() > 2) {
                    if (a[2]->k == HxK::ArrayLit) {
                        std::string joined;
                        bool literal = true;
                        for (const HxPtr& i : a[2]->list) {
                            if (i->k != HxK::Int) literal = false;
                            else joined += (joined.empty() ? "" : ",") + numText(i->num);
                        }
                        indices = literal ? luaStr(joined) : L(a[2]);
                    } else {
                        indices = L(a[2]);
                    }
                }
                return callVal("addAnimationByIndices(" + tag + ", " + arg(a, 0, "''") + ", " + arg(a, 1, "''") + ", " + indices + ", " + arg(a, 4, "24") + ", " + arg(a, 5, "true") + ")");
            }
            if (name == "addBySymbol" || name == "addBySymbolIndices") {
                std::string lit = literalTag(head);
                if (lit.empty()) throw Dropped{"animation." + name + "()"};
                bool picked = name == "addBySymbolIndices";
                std::string code = (picked ? "addAnimationBySymbolIndices(" : "addAnimationBySymbol(") + tag;
                for (size_t i = 0; i < a.size() && i < (picked ? 5u : 4u); i++) code += ", " + L(a[i]);
                return callVal(code + ")");
            }
            if (name == "add") return callVal("addAnimation(" + tag + ", " + arg(a, 0, "''") + ", " + arg(a, 1, "{}") + ", " + arg(a, 2, "24") + ", " + arg(a, 3, "true") + ")");
        }
        if (subIs(v, ".animation.curAnim") && name == "finish") return callVal("callMethod(" + joinPath(v, ".finish") + ", {})");
        if (name == "copyFrom" && a.size() == 1) {
            Val other = ev(a[0]);
            Val from = asObj(other);
            std::string x = from.k == VK::Obj ? "getProperty(" + joinPath(from, ".x") + ")" : prefix(other) + ".x";
            std::string y = from.k == VK::Obj ? "getProperty(" + joinPath(from, ".y") + ")" : prefix(other) + ".y";
            emitPre("setProperty(" + joinPath(v, ".x") + ", " + x + ")");
            return callVal("setProperty(" + joinPath(v, ".y") + ", " + y + ")");
        }
        if (name == "set" && a.size() <= 2) {
            if (a.empty()) {
                emitPre("setProperty(" + joinPath(v, ".x") + ", 0)");
                return callVal("setProperty(" + joinPath(v, ".y") + ", 0)");
            }
            if (subIs(v, ".scale")) return callVal("scaleObject(" + tag + ", " + arg(a, 0, "1") + ", " + (a.size() > 1 ? L(a[1]) : arg(a, 0, "1")) + ", false)");
            if (subIs(v, ".scrollFactor")) return callVal("setScrollFactor(" + tag + ", " + arg(a, 0, "1") + ", " + (a.size() > 1 ? L(a[1]) : arg(a, 0, "1")) + ")");
            std::string x = arg(a, 0, "0");
            std::string y = a.size() > 1 ? L(a[1]) : x;
            emitPre("setProperty(" + joinPath(v, ".x") + ", " + x + ")");
            return callVal("setProperty(" + joinPath(v, ".y") + ", " + y + ")");
        }
        (void)line;
        return callVal("callMethod(" + joinPath(v, "." + name) + ", " + callArgs(a) + ")");
    }

    Val luaMethod(const Val& base, const std::string& name, const std::vector<HxPtr>& a, int line) {
        if (!base.dead.empty()) return base;
        if ((name == "put" || name == "putWeak") && a.empty()) return noneVal();
        static const std::set<std::string> ansi = {"bold", "dim", "italic", "underline", "inverse", "hidden", "strikethrough", "reset", "black", "red", "green",
            "yellow", "blue", "magenta", "cyan", "white", "toFlxSoundAsset", "toFlxGraphicAsset"};
        if (a.empty() && (ansi.count(name) || name.compare(0, 3, "bg_") == 0)) return base;
        std::string b = prefix(base);
        if (hasFunction(a) && base.tagKind.empty() && !base.arr && !base.map && name != "filter" && name != "map" && name != "sort" && name != "push")
        {
            if (name == "forEachLayer" || name == "forEachFrame" || name == "forEachElement") throw Dropped{"timeline." + name + "()"};
            throw Unsupported{name + "() takes a function here, so it stays in Haxe"};
        }
        if (base.tagKind == "tween") {
            if (name == "cancel" || name == "destroy") return callVal(useHelper("hx_cancelTween") + "(" + b + ")");
            throw Unsupported{"tween." + name + "() has no Lua equivalent"};
        }
        if (base.tagKind == "timer") {
            if (name == "start") {
                startTimer(b, a.size() > 0 ? a[0] : nullptr, a.size() > 1 ? a[1] : nullptr, a.size() > 2 ? a[2] : nullptr, line);
                return base;
            }
            if (name == "cancel" || name == "destroy") return callVal("cancelTimer(" + b + ")");
            if (name == "reset") return callVal("runTimer(" + b + ", " + arg(a, 0, "1") + ")");
            throw Unsupported{"timer." + name + "() has no Lua equivalent"};
        }
        if (base.tagKind == "sound") {
            if (name == "stop" || name == "destroy" || name == "kill") return callVal("stopSound(" + b + ")");
            if (name == "pause") return callVal("pauseSound(" + b + ")");
            if (name == "resume" || name == "play") return callVal("resumeSound(" + b + ")");
            if (name == "fadeOut") return callVal("soundFadeOut(" + b + ", " + arg(a, 0, "1") + ", " + arg(a, 1, "0") + ")");
            if (name == "fadeIn") return callVal("soundFadeIn(" + b + ", " + arg(a, 0, "1") + ", " + arg(a, 1, "0") + ", " + arg(a, 2, "1") + ")");
            throw Unsupported{"sound." + name + "() has no Lua equivalent"};
        }
        static const std::map<std::string, std::string> extensions = {{"startsWith", "hx_startsWith"}, {"endsWith", "hx_endsWith"},
            {"replace", "hx_replace"}, {"trim", "hx_trim"}, {"ltrim", "hx_ltrim"}, {"rtrim", "hx_rtrim"}, {"lpad", "hx_lpad"}, {"rpad", "hx_rpad"}};
        auto ext = extensions.find(name);
        if (ext != extensions.end() && (base.str || name != "replace" || a.size() == 2)) {
            Val v = lua(useHelper(ext->second) + "(" + b + (a.empty() ? "" : ", " + argList(a)) + ")");
            v.str = name != "startsWith" && name != "endsWith";
            return v;
        }
        if (name == "push") {
            Val v = a.empty() ? lua("nil") : ev(a[0]);
            return callVal("table.insert(" + b + ", " + rd(v) + ")");
        }
        if (name == "pop") return lua("table.remove(" + b + ")");
        if (name == "shift") return lua("table.remove(" + b + ", 1)");
        if (name == "unshift") return callVal("table.insert(" + b + ", 1, " + arg(a, 0, "nil") + ")");
        if (name == "insert") return callVal("table.insert(" + b + ", " + (a.empty() ? "1" : L(a[0], P_ADD)) + " + 1, " + arg(a, 1, "nil") + ")");
        if (name == "join") return strVal("table.concat(" + b + ", " + arg(a, 0, "','") + ")");
        if (name == "copy") {
            Val v = lua(useHelper("hx_copy") + "(" + b + ")");
            v.arr = base.arr;
            v.map = base.map;
            v.sprArr = base.sprArr;
            return v;
        }
        if (name == "toString") return strVal("tostring(" + b + ")");
        if (name == "toUpperCase") return strVal("string.upper(" + b + ")");
        if (name == "toLowerCase") return strVal("string.lower(" + b + ")");
        if (name == "charAt") {
            std::string i = a.empty() ? "0" : L(a[0], P_ADD);
            return strVal("string.sub(" + b + ", " + i + " + 1, " + i + " + 1)");
        }
        if (name == "charCodeAt") return numVal("string.byte(" + b + ", " + (a.empty() ? "0" : L(a[0], P_ADD)) + " + 1)");
        if (name == "substr") return strVal(useHelper("hx_substr") + "(" + b + ", " + argList(a) + ")");
        if (name == "substring") return strVal(useHelper("hx_substring") + "(" + b + ", " + argList(a) + ")");
        if (name == "split") {
            Val v = lua(useHelper("hx_split") + "(" + b + ", " + arg(a, 0, "''") + ")");
            v.arr = true;
            return v;
        }
        if (base.map) {
            if (name == "get") return lua(b + "[" + arg(a, 0, "nil") + "]");
            if (name == "set") return callVal(useHelper("hx_set") + "(" + b + ", " + argList(a) + ")");
            if (name == "exists") return lua(b + "[" + arg(a, 0, "nil") + "] ~= nil", P_CMP);
            if (name == "remove") return callVal(useHelper("hx_mapRemove") + "(" + b + ", " + arg(a, 0, "nil") + ")");
            if (name == "keys") {
                Val v = lua(useHelper("hx_keys") + "(" + b + ")");
                v.arr = true;
                return v;
            }
            if (name == "clear") return callVal(useHelper("hx_clear") + "(" + b + ")");
        }
        if (name == "get") return lua(b + "[" + arg(a, 0, "nil") + "]");
        if (name == "set") {
            helpers_.insert("hx_set");
            if (a.empty()) throw Unsupported{"set() needs a value"};
            return callVal("hx_set(" + b + ", " + argList(a) + ")");
        }
        if (name == "exists") return lua(b + "[" + arg(a, 0, "nil") + "] ~= nil", P_CMP);
        if (name == "indexOf") return numVal(useHelper("hx_indexOf") + "(" + b + ", " + arg(a, 0, "nil") + ")");
        if (name == "lastIndexOf") return numVal(useHelper("hx_lastIndexOf") + "(" + b + ", " + arg(a, 0, "nil") + ")");
        if (name == "contains") return lua(useHelper("hx_contains") + "(" + b + ", " + arg(a, 0, "nil") + ")");
        if (name == "remove") return lua(useHelper("hx_remove") + "(" + b + ", " + arg(a, 0, "nil") + ")");
        if (name == "concat") {
            Val v = lua(useHelper("hx_concat") + "(" + b + ", " + arg(a, 0, "{}") + ")");
            v.arr = true;
            return v;
        }
        if (name == "slice") {
            Val v = lua(useHelper("hx_slice") + "(" + b + ", " + argList(a) + ")");
            v.arr = true;
            return v;
        }
        if (name == "splice") {
            Val v = lua(useHelper("hx_splice") + "(" + b + ", " + argList(a) + ")");
            v.arr = true;
            return v;
        }
        if (name == "reverse") return callVal(useHelper("hx_reverse") + "(" + b + ")");
        if (name == "filter" || name == "map") {
            Val v = lua(useHelper("hx_" + name) + "(" + b + ", " + arg(a, 0, "nil") + ")");
            v.arr = true;
            return v;
        }
        if (name == "sort") return callVal("table.sort(" + b + ", function(hx_a, hx_b) return " + (a.empty() ? "hx_a < hx_b" : prefix(ev(a[0])) + "(hx_a, hx_b) < 0") + " end)");
        if (name == "resize") return noneVal();
        if (isIdent(name) && !kLuaKeywords.count(name)) return callVal(b + "." + name + "(" + argList(a) + ")");
        throw Unsupported{name + "() has no Lua equivalent"};
    }

    Val eventCall(const Val& base, const std::string& name, const std::vector<HxPtr>& a, int line) {
        if (name == "cancel" || name == "cancelEvent" || name == "preventDefault") {
            if (!cancelable_) {
                issue(line, "this Psych callback can't be cancelled; event." + name + "() was dropped.");
                return noneVal();
            }
            cancelUsed_ = true;
            return callVal("hx_stop = true");
        }
        if ((name == "cancelAnim" || name == "preventAnim") && (eventCall_ == "goodNoteHitPre" || eventCall_ == "opponentNoteHitPre"))
            return callVal("setPropertyFromGroup('notes', id, 'noAnimation', true)");
        if (name == "cancelAnim" || name == "preventAnim" || name == "cancelStrumGlow" || name == "preventStrumGlow" || name == "preventDeletion" ||
            name == "cancelDeletion") {
            issue(line, "event." + name + "() has no Psych equivalent and was dropped.");
            return noneVal();
        }
        if ((name == "getString" || name == "getFloat" || name == "getInt" || name == "getBool" || name == "getDynamic") && !a.empty() &&
            a[0]->k == HxK::Str && (base.path == "eventData" || base.path.empty())) {
            std::string raw = valueRead(a[0]->s, 0);
            if (raw == "nil") return lua("nil");
            std::string plain = raw;
            size_t valuePos = raw.find("value");
            if (valuePos != std::string::npos) plain = raw.substr(valuePos, 6);
            if (name == "getFloat" || name == "getInt") return numVal("tonumber(" + plain + ")");
            if (name == "getBool") return lua(plain + " == 'true'", P_CMP);
            return strVal(plain);
        }
        Val v = base;
        v.path += (v.path.empty() ? "" : ".") + name + "()";
        auto f = eventMap_.find(v.path);
        if (f != eventMap_.end()) return lua(f->second, f->second.find(' ') == std::string::npos ? P_ATOM : P_OR);
        throw Unsupported{"event." + v.path + " has no Psych equivalent"};
    }

    Val assignExpr(const HxPtr& n) {
        Out o;
        assignTo(n->a, n->s, ev(n->b), o);
        std::string target;
        try {
            target = L(n->a);
        } catch (const Unsupported&) {
            target = "nil";
        }
        std::string body;
        for (const std::string& l : o.lines) body += l + " ";
        return lua("(function() " + body + "return " + target + " end)()");
    }

    std::string compound(const std::string& op, const std::string& current, const Val& value) {
        std::string bin = op.substr(0, op.size() - 1);
        if (bin == "+" && value.str) return current + " .. " + rd(value, P_CAT);
        static const std::map<std::string, std::string> bits = {{"&", "bit.band"}, {"|", "bit.bor"}, {"^", "bit.bxor"}, {"<<", "bit.lshift"},
            {">>", "bit.arshift"}, {">>>", "bit.rshift"}};
        auto b = bits.find(bin);
        if (b != bits.end()) return b->second + "(" + current + ", " + rd(value) + ")";
        if (bin == "??") return useHelper("hx_coalesce") + "(" + current + ", " + rd(value) + ")";
        int prec = bin == "+" || bin == "-" ? P_ADD : P_MUL;
        return current + " " + bin + " " + rd(value, prec + 1);
    }

    void assignTo(const HxPtr& target, const std::string& op, const Val& value, Out& out) {
        HxPtr t = target;
        while (t->k == HxK::Paren) t = t->a;
        if (t->k == HxK::Ident || (t->k == HxK::Field && t->a->k == HxK::This && (fields_.count(t->s) || !findSym(t->s)))) {
            const std::string& name = t->s;
            Sym* s = t->k == HxK::Ident ? findSym(name) : nullptr;
            if (!s) {
                auto f = fields_.find(name);
                if (f != fields_.end()) s = &f->second;
            }
            if (!s) {
                Val g = t->k == HxK::Ident ? global(name, t->line) : global(name, t->line);
                assignVal(g, op, value, out, t->line);
                return;
            }
            if (s->kind == "event" || s->kind == "self") throw Unsupported{"this can't be reassigned in Lua"};
            if (!s->dead.empty()) {
                if (!value.dead.empty() || (value.k == VK::Lua && value.lua == "nil")) return;
                throw Dropped{s->dead};
            }
            if (!value.dead.empty()) {
                noteDead(value.dead);
                if (s->spr && s->lit) return;
                out.line(s->lua + " = nil");
                return;
            }
            if (s->spr && s->lit) {
                if (value.k == VK::Obj && value.segs.size() == 1 && value.segs[0].lit && luaStr(value.segs[0].text) == s->lua) return;
                throw Unsupported{"a sprite field can't be pointed at another object in Lua"};
            }
            std::string current = s->lua;
            if (op == "=") {
                if (value.k == VK::Obj && value.segs.size() == 1) {
                    s->spr = true;
                    s->text = value.text;
                    s->hx = s->hx || value.hx;
                    s->shader = s->shader || value.shader;
                    out.line(s->lua + " = " + tagExpr(value));
                    return;
                }
                if (!value.tagKind.empty()) s->kind = value.tagKind;
                if (value.sprArr) s->sprArr = true;
                if (value.none) return;
                out.line(s->lua + " = " + rd(value));
                return;
            }
            out.line(s->lua + " = " + compound(op, current, value));
            return;
        }
        Val base;
        if (t->k == HxK::Field) {
            if (t->a->k == HxK::This) base = ident(t->s, t->line);
            else base = field(ev(t->a), t->s, t->line);
        } else if (t->k == HxK::Index) {
            base = index(t);
        } else {
            throw Unsupported{"this assignment target has no Lua equivalent"};
        }
        assignVal(base, op, value, out, t->line);
    }

    void assignVal(const Val& target, const std::string& op, const Val& value, Out& out, int line) {
        if (!target.dead.empty()) throw Dropped{target.dead};
        if (target.path.compare(0, 9, "readonly:") == 0) throw Dropped{"changing " + target.path.substr(9)};
        if (target.path.compare(0, 6, "layer:") == 0) {
            std::string key = target.path.substr(6);
            if (quoted(key) && value.isNum) zIndex_[key.substr(1, key.size() - 2)] = std::strtod(value.lua.c_str(), nullptr) >= opt_.characterLayer ? "true" : "false";
            layered_ = true;
            out.line("hx_z[" + key + "] = " + (op == "=" ? rd(value) : compound(op, target.lua, value)));
            return;
        }
        if (target.path.compare(0, 7, "suffix:") == 0) {
            std::string field = target.path.substr(7);
            std::string text = rd(value, P_CAT);
            auto joined = [&](const std::string& head) {
                return quoted(text) ? luaStr(head + text.substr(1, text.size() - 2)) : luaStr(head) + " .. " + text;
            };
            const std::string over = "setPropertyFromClass('substates.GameOverSubstate', ";
            if (field == "GameOverSubstate.blueBallSuffix") out.line(over + "'deathSoundName', " + joined("fnf_loss_sfx") + ")");
            else if (field == "GameOverSubstate.musicSuffix") {
                out.line(over + "'loopSoundName', " + joined("gameOver") + ")");
                out.line(over + "'endSoundName', " + joined("gameOverEnd") + ")");
            } else if (field == "PauseSubState.musicSuffix") out.line("setPropertyFromClass('substates.PauseSubState', 'songName', " + joined("breakfast") + ")");
            else throw Dropped{"changing " + field};
            return;
        }
        if (target.path.compare(0, 6, "strum:") == 0) {
            std::string next = op == "=" ? rd(value) : compound(op, target.lua, value);
            out.line(useHelper("hx_moveStrums") + "(" + luaStr(target.cls) + ", " + luaStr(target.path.substr(6)) + ", " + next + ")");
            return;
        }
        if (!value.dead.empty()) {
            if (target.k == VK::Obj || target.k == VK::Game || target.k == VK::Cls) throw Dropped{value.dead};
        }
        if (target.k == VK::Lua && target.path.compare(0, 7, "shader:") == 0) {
            std::string name = target.path.substr(7);
            Val next = value;
            if (op != "=") next = numVal(compound(op, target.lua, value));
            out.line(shaderWrite(target.cls, name, next));
            return;
        }
        if (target.k == VK::Obj && target.shader && !target.path.empty() && target.path != "data") {
            Val head = target;
            head.segs.resize(1);
            if (op != "=") throw Unsupported{"this shader value can't be changed from Lua"};
            out.line(shaderWrite(tagExpr(head), target.path, value));
            return;
        }
        switch (target.k) {
            case VK::Obj: {
                if (target.segs.size() < 2) throw Unsupported{"a sprite can't be replaced in Lua"};
                const Seg& last = target.segs.back();
                Val owner = target;
                owner.segs.pop_back();
                std::string tag = tagOf(owner);
                if (last.lit && owner.segs.size() == 1) {
                    if (last.text == ".cameras" || last.text == ".camera") {
                        std::string cam = "game";
                        if (value.k == VK::Lua && value.lua.size() > 2 && value.lua.front() == '{') {
                            if (value.lua.find("camHUD") != std::string::npos) cam = "hud";
                            else if (value.lua.find("camOther") != std::string::npos) cam = "other";
                        } else if (value.k == VK::Obj) {
                            std::string c = cameraName(value);
                            if (!c.empty()) cam = c;
                        }
                        out.line("setObjectCamera(" + tag + ", " + luaStr(cam) + ")");
                        return;
                    }
                    if (last.text == ".frames") {
                        out.line("loadFrames(" + tag + ", " + rd(value) + ")");
                        return;
                    }
                    if (last.text == ".shader") {
                        Val held = asObj(value);
                        if (held.k == VK::Obj) out.line("setProperty(" + pathExpr(target) + ", " + objArg(held) + ", false, true)");
                        else if (value.k == VK::Lua && value.lua == "nil") out.line("setProperty(" + pathExpr(target) + ", nil)");
                        else if (value.k == VK::Lua && !value.call) out.line("setProperty(" + pathExpr(target) + ", instanceArg(" + rd(value) + "), false, true)");
                        else throw Unsupported{"this shader can't be reached from Lua"};
                        return;
                    }
                    if (last.text == ".color" && op == "=") {
                        std::string c;
                        if (!value.hex.empty()) c = "getColorFromHex(" + luaStr(value.hex) + ")";
                        else c = rd(value);
                        out.line("setProperty(" + pathExpr(target) + ", " + c + ")");
                        return;
                    }
                }
                std::string path = pathExpr(target);
                static const std::set<std::string> objects = {".frames", ".frame", ".graphic", ".clipRect", ".onComplete", ".finishCallback"};
                Val held = asObj(value);
                bool object = held.k == VK::Obj && (held.segs.size() == 1 || (last.lit && objects.count(last.text)));
                if (op == "=" && object) out.line("setProperty(" + path + ", " + objArg(held) + ", false, true)");
                else if (op == "=") out.line("setProperty(" + path + ", " + rd(value) + ")");
                else out.line("setProperty(" + path + ", " + compound(op, "getProperty(" + path + ")", value) + ")");
                return;
            }
            case VK::Game: {
                if (target.segs.empty()) throw Unsupported{"PlayState can't be replaced"};
                std::string path = pathExpr(target);
                Val held = asObj(value);
                if (target.segs.size() == 1 && target.segs[0].lit && isIdent(target.segs[0].text) && !kPlayFields.count(target.segs[0].text)) {
                    if (!codename_) throw Dropped{"PlayState." + target.segs[0].text};
                    if (held.k == VK::Obj && held.segs.size() == 1) throw Dropped{"PlayState." + target.segs[0].text};
                    out.line("setVar(" + path + ", " + (op == "=" ? rd(value) : compound(op, "getVar(" + path + ")", value)) + ")");
                    return;
                }
                if (op == "=" && held.k == VK::Obj && held.segs.size() == 1) out.line("setProperty(" + path + ", " + objArg(held) + ", false, true)");
                else if (op == "=") out.line("setProperty(" + path + ", " + rd(value) + ")");
                else out.line("setProperty(" + path + ", " + compound(op, "getProperty(" + path + ")", value) + ")");
                return;
            }
            case VK::Cls: {
                if (target.segs.empty()) throw Unsupported{"a class can't be replaced"};
                std::string path = pathExpr(target);
                std::string cls = luaStr(target.cls);
                if (op == "=") out.line("setPropertyFromClass(" + cls + ", " + path + ", " + rd(value) + ")");
                else out.line("setPropertyFromClass(" + cls + ", " + path + ", " + compound(op, "getPropertyFromClass(" + cls + ", " + path + ")", value) + ")");
                return;
            }
            case VK::Lua: {
                if (target.call) throw Unsupported{"this value can't be assigned in Lua"};
                if (value.dead.size()) {
                    out.line(target.lua + " = nil");
                    return;
                }
                if (target.tagKind == "sound") throw Unsupported{"sound fields are set with Lua functions"};
                std::string current = target.lua;
                if (current.compare(0, 15, "getSoundVolume(") == 0) {
                    out.line("setSoundVolume(" + current.substr(15, current.size() - 16) + ", " + rd(value) + ")");
                    return;
                }
                if (current.find('(') != std::string::npos && current.back() == ')') throw Unsupported{"this value can't be assigned in Lua"};
                if (op == "=") out.line(current + " = " + rd(value));
                else out.line(current + " = " + compound(op, current, value));
                return;
            }
            case VK::Event:
                if (eventKind_ == "note") {
                    auto hit = hitFields().find(target.path);
                    bool early = eventCall_ == "goodNoteHitPre" || eventCall_ == "opponentNoteHitPre" || eventCall_ == "onSpawnNote";
                    std::string note = hit != hitFields().end() && early ? hit->second : noteField(target.path);
                    if (target.path == "healthChange" && eventCall_ == "noteMiss" && op == "=") {
                        std::string change = rd(value, P_ADD + 1);
                        if (!change.empty() && change[0] == '-') change = "(" + change + ")";
                        out.line("addHealth(getPropertyFromGroup('notes', id, 'missHealth')" + (change == "0" ? "" : " + " + change) + ")");
                        return;
                    }
                    if (!note.empty()) {
                        std::string current = "getPropertyFromGroup('notes', id, " + luaStr(note) + ")";
                        out.line("setPropertyFromGroup('notes', id, " + luaStr(note) + ", " + (op == "=" ? rd(value) : compound(op, current, value)) + ")");
                        return;
                    }
                }
                issue(line, "changing event." + target.path + " has no Psych equivalent and was dropped.");
                return;
            default:
                throw Unsupported{"this assignment has no Lua equivalent"};
        }
    }

    std::string function(const std::vector<HxParam>& params, const HxPtr& body, const std::map<std::string, Sym>& bind, bool raw = false) {
        pushScope();
        std::string names;
        for (size_t i = 0; i < params.size(); i++) {
            if (i) names += ", ";
            if (raw) {
                names += params[i].name;
                continue;
            }
            Sym& s = declare(params[i].name);
            applyType(s, params[i].type, nullptr);
            if (looksSprite(params[i].name, params[i].type)) {
                s.spr = true;
                s.hx = typeIsHeld(params[i].type) || params[i].type.empty();
            }
            if (shaderName(params[i].type)) s.spr = s.hx = s.shader = true;
            names += s.lua;
        }
        for (const auto& b : bind) {
            Sym& s = scopes_.back()[b.first];
            s = b.second;
        }
        Out o;
        o.depth = 1;
        auto* savedPre = pre_;
        int savedLoop = loopDepth_;
        bool savedCallback = inCallback_;
        bool savedCreate = inCreate_;
        auto savedLabels = continueLabels_;
        auto savedUsed = continueUsed_;
        loopDepth_ = 0;
        inCallback_ = false;
        inCreate_ = false;
        continueLabels_.clear();
        continueUsed_.clear();
        for (const HxParam& p : params) {
            if (raw || !p.value) continue;
            Sym* s = findSym(p.name);
            std::vector<std::string> pre;
            pre_ = &pre;
            std::string value = "nil";
            try {
                value = L(p.value);
            } catch (const Unsupported&) {
                pre.clear();
            } catch (const Dropped&) {
                pre.clear();
            }
            if (value == "nil") continue;
            for (const std::string& l : pre) o.line(l);
            o.line("if " + s->lua + " == nil then " + s->lua + " = " + value + " end");
        }
        if (body) {
            if (body->k == HxK::Block) block(body->list, o);
            else statement(body, o, true);
        }
        pre_ = savedPre;
        loopDepth_ = savedLoop;
        inCallback_ = savedCallback;
        inCreate_ = savedCreate;
        continueLabels_ = savedLabels;
        continueUsed_ = savedUsed;
        popScope();
        std::string out = "function(" + names + ")\n";
        for (const std::string& l : o.lines) out += l + "\n";
        return out + "end";
    }

    void block(const std::vector<HxPtr>& list, Out& out) {
        for (size_t i = 0; i < list.size(); i++) statement(list[i], out, i + 1 == list.size());
    }

    std::string haxeFor(const HxPtr& n, std::string& bring) {
        std::string text = src_.substr(n->start, n->end - n->start);
        std::set<std::string> brought;
        std::set<std::string> imports;
        std::set<std::string> bridgedCalls;
        std::set<std::string> local;
        walk(n, [&](const HxPtr& x) {
            if (x->k == HxK::Var || x->k == HxK::For) for (const std::string& name : x->names) local.insert(name);
            if (x->k == HxK::Func) for (const HxParam& q : x->params) local.insert(q.name);
        });
        auto identChar = [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_'; };
        std::string out;
        size_t i = 0;
        while (i < text.size()) {
            char c = text[i];
            if (c == '"' || c == '\'') {
                char q = c;
                size_t j = i + 1;
                while (j < text.size() && text[j] != q) j += text[j] == '\\' ? 2 : 1;
                j = std::min(j + 1, text.size());
                out += text.substr(i, j - i);
                i = j;
                continue;
            }
            if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
                size_t j = text.find('\n', i);
                if (j == std::string::npos) j = text.size();
                i = j;
                continue;
            }
            if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
                size_t j = i;
                while (j < text.size() && (std::isalnum(static_cast<unsigned char>(text[j])) || text[j] == '_')) j++;
                std::string word = text.substr(i, j - i);
                bool member = i > 0 && text[i - 1] == '.';
                bool thisMember = i >= 5 && text.compare(i - 5, 5, "this.") == 0;
                if (thisMember) {
                    out.erase(out.size() - 5);
                    member = false;
                }
                size_t after = j;
                while (after < text.size() && text[after] == ' ') after++;
                bool key = after < text.size() && text[after] == ':' && !out.empty() && (out.find_last_not_of(" \n\t\r") != std::string::npos) &&
                    (out[out.find_last_not_of(" \n\t\r")] == '{' || out[out.find_last_not_of(" \n\t\r")] == ',');
                if (!member && !key) {
                    Sym* s = local.count(word) ? nullptr : findSym(word);
                    if (!s && !local.count(word)) {
                        auto f = fields_.find(word);
                        if (f != fields_.end()) s = &f->second;
                    }
                    if (s && !s->dead.empty()) throw Dropped{s->dead};
                    if (s && s->kind == "event") throw Dropped{"the event object"};
                    if (s && (s->bound || s->kind == "timerParam" || s->kind == "tweenParam")) {
                        size_t k = j;
                        while (k < text.size() && (text[k] == '.' || identChar(text[k]))) k++;
                        throw Dropped{text.substr(i, k - i)};
                    }
                    if (s) {
                        if (s->kind == "self") {
                            imports.insert("psychlua.LuaUtils");
                            out += "LuaUtils.getObjectDirectly(hx_self)";
                            brought.insert("hx_self");
                        } else if (s->spr && s->lit) {
                            out += "game.getLuaObject(\"" + s->lua.substr(1, s->lua.size() - 2) + "\")";
                        } else if (s->spr) {
                            imports.insert("psychlua.LuaUtils");
                            out += "LuaUtils.getObjectDirectly(" + s->lua + ")";
                            brought.insert(s->lua);
                        } else {
                            out += s->lua;
                            brought.insert(s->lua);
                        }
                        i = j;
                        continue;
                    }
                    if (methods_.count(word) && j < text.size() && text[j] == '(' && !local.count(word)) {
                        bridge_ = true;
                        registered_.insert(word);
                        size_t k = j + 1;
                        while (k < text.size() && std::isspace(static_cast<unsigned char>(text[k]))) k++;
                        out += "hx_" + word + "(";
                        bridgedCalls.insert(word);
                        i = j + 1;
                        continue;
                    }
                    if (!local.count(word)) {
                        std::string gone = missingClass(word);
                        if (!gone.empty()) throw Dropped{gone};
                        if (std::isupper(static_cast<unsigned char>(word[0]))) {
                            auto known = kHaxePaths.find(word);
                            std::string imp = importOf(word);
                            std::string path = known != kHaxePaths.end() ? known->second : imp.empty() ? "" : psychClass(imp);
                            std::string last = lastSegment(path);
                            if (!path.empty() && path.compare(0, 7, "funkin.") != 0 && !kHaxeGlobals.count(last)) {
                                imports.insert(path);
                                out += last;
                                i = j;
                                continue;
                            }
                        }
                    }
                    if (kind_ == "stage" && !codename_) {
                        if (word == "getBoyfriend" || word == "getDad" || word == "getGirlfriend") {
                            size_t k = j;
                            if (k + 1 < text.size() && text[k] == '(' && text[k + 1] == ')') {
                                out += word == "getBoyfriend" ? "game.boyfriend" : word == "getDad" ? "game.dad" : "game.gf";
                                i = k + 2;
                                continue;
                            }
                        }
                        if (word == "getNamedProp") {
                            imports.insert("psychlua.LuaUtils");
                            out += "LuaUtils.getObjectDirectly";
                            i = j;
                            continue;
                        }
                    }
                }
                out += word;
                i = j;
                continue;
            }
            out += c;
            i++;
        }
        static const std::vector<std::pair<std::string, std::string>> swaps = {{"PlayState.instance.currentStage.getBoyfriend()", "game.boyfriend"},
            {"PlayState.instance.currentStage.getDad()", "game.dad"}, {"PlayState.instance.currentStage.getGirlfriend()", "game.gf"},
            {"PlayState.instance.currentStage.getNamedProp(", "getVar("}, {"PlayState.instance", "game"}, {".playAnimation(", ".playAnim("},
            {"Conductor.instance.", "Conductor."}, {"FunkinSprite", "FlxSprite"}, {"currentCameraZoom", "defaultCamZoom"},
            {"Conductor.currentBeat", "game.curBeat"}, {"Conductor.currentStep", "game.curStep"}, {"FunkinSound", "FlxSound"}};
        for (const auto& s : swaps) {
            size_t pos = 0;
            while ((pos = out.find(s.first, pos)) != std::string::npos) {
                out.replace(pos, s.first.size(), s.second);
                pos += s.second.size();
            }
        }
        std::string head;
        for (const std::string& path : imports) head += "import " + path + ";\n";
        for (const std::string& name : bridgedCalls) {
            size_t count = 0;
            for (const HxMember& m : script_.members) if (m.isFunction && m.name == name) count = m.params.size();
            std::string params;
            for (size_t k = 0; k < count; k++) params += (k ? ", ?p" : "?p") + std::to_string(k + 1);
            std::string plain;
            for (size_t k = 0; k < count; k++) plain += ", p" + std::to_string(k + 1);
            head += "function hx_" + name + "(" + params + ") return parentLua.call(\"hxCall_" + uniq_ + "\", [\"" + name + "\"" + plain + "]);\n";
        }
        out = head + out;
        bring.clear();
        for (const std::string& b : brought) {
            if (!bring.empty()) bring += ", ";
            bring += b + " = " + b;
        }
        return out;
    }

    std::string longString(const std::string& raw) {
        std::string text = raw;
        if (!text.empty() && text.back() == ']') text += ' ';
        std::string eq;
        while (text.find("]" + eq + "]") != std::string::npos) eq += "=";
        return "[" + eq + "[" + text + "]" + eq + "]";
    }

    Sym* luaTarget(const HxPtr& t) {
        std::string name = assignedName(t);
        if (name.empty()) return nullptr;
        Sym* s = t->k == HxK::Ident ? findSym(name) : nullptr;
        if (!s) {
            auto f = fields_.find(name);
            if (f != fields_.end()) s = &f->second;
        }
        if (!s || s->spr || s->bound || !s->kind.empty() || !s->dead.empty()) return nullptr;
        return s;
    }

    void dropped(const HxPtr& n, Out& out, const std::string& what) {
        noteDead(what);
        if (n->k == HxK::Var) {
            for (const std::string& name : n->names) {
                if (findSym(name) && scopes_.back().count(name) && scopes_.back()[name].dead.empty() && n->names.size() > 1) continue;
                Sym& s = declare(name);
                s.dead = what;
            }
            return;
        }
        if (n->k == HxK::Return) {
            out.line("do return end");
            return;
        }
        if (n->k == HxK::Assign && n->s == "=") {
            std::string name = assignedName(n->a);
            Sym* s = findSym(name);
            auto field = fields_.find(name);
            if (s) s->dead = what;
            else if (field != fields_.end() && creations_[name] <= 1 && (field->second.spr || isCreation(n->b))) field->second.dead = what;
        }
    }

    void fallback(const HxPtr& n, Out& out, const std::string& why) {
        fallbacks_++;
        std::string bring;
        std::string code = haxeFor(n, bring);
        std::string call = "runHaxeCode(" + longString(code) + (bring.empty() ? "" : ", {" + bring + "}") + ")";
        if (n->k == HxK::Var && n->names.size() == 1 && n->list[0]) {
            std::string bring2;
            std::string expr = haxeFor(n->list[0], bring2);
            Sym& s = declare(n->names[0]);
            out.line("local " + s.lua + " = runHaxeCode(" + longString(expr) + (bring2.empty() ? "" : ", {" + bring2 + "}") + ")");
        } else if (n->k == HxK::Assign && n->s == "=" && luaTarget(n->a)) {
            std::string bring2;
            std::string expr = haxeFor(n->b, bring2);
            out.line(luaTarget(n->a)->lua + " = runHaxeCode(" + longString(expr) + (bring2.empty() ? "" : ", {" + bring2 + "}") + ")");
        } else if (n->k == HxK::Return && n->a) {
            std::string bring2;
            std::string expr = haxeFor(n->a, bring2);
            out.line("do return runHaxeCode(" + longString(expr) + (bring2.empty() ? "" : ", {" + bring2 + "}") + ") end");
        } else if (n->k == HxK::Var) {
            for (const std::string& name : n->names) {
                Sym& s = declare(name);
                out.line("local " + s.lua);
            }
            out.line(call);
        } else {
            out.line(call);
        }
        issue(n->line, "kept as Haxe inside runHaxeCode: " + why + ".");
    }

    void statement(const HxPtr& n, Out& out, bool last) {
        int savedLine = currentLine_;
        currentLine_ = n->line;
        struct Restore {
            int& ref;
            int value;
            ~Restore() { ref = value; }
        } restore{currentLine_, savedLine};
        Out tmp;
        tmp.depth = out.depth;
        std::vector<std::string> pre;
        auto* savedPre = pre_;
        pre_ = &pre;
        size_t scopeDepth = scopes_.size();
        int savedLoop = loopDepth_;
        bool savedCreate = inCreate_;
        bool savedCallback = inCallback_;
        auto savedLabels = continueLabels_;
        auto savedUsed = continueUsed_;
        size_t scopeSize = scopes_.empty() ? 0 : scopes_.back().size();
        std::map<std::string, Sym> savedScope = scopes_.empty() ? std::map<std::string, Sym>() : scopes_.back();
        try {
            emit(n, tmp, last);
            pre_ = savedPre;
            for (const std::string& l : pre) out.line(l);
            out.append(tmp);
        } catch (const Dropped& d) {
            pre_ = savedPre;
            wantTag_.clear();
            while (scopes_.size() > scopeDepth) scopes_.pop_back();
            if (!scopes_.empty() && scopes_.back().size() != scopeSize) scopes_.back() = savedScope;
            loopDepth_ = savedLoop;
            inCreate_ = savedCreate;
            inCallback_ = savedCallback;
            continueLabels_ = savedLabels;
            continueUsed_ = savedUsed;
            dropped(n, out, d.what);
        } catch (const Unsupported& u) {
            pre_ = savedPre;
            wantTag_.clear();
            while (scopes_.size() > scopeDepth) scopes_.pop_back();
            if (!scopes_.empty() && scopes_.back().size() != scopeSize) scopes_.back() = savedScope;
            loopDepth_ = savedLoop;
            inCreate_ = savedCreate;
            inCallback_ = savedCallback;
            continueLabels_ = savedLabels;
            continueUsed_ = savedUsed;
            try {
                fallback(n, out, u.why);
            } catch (const Dropped& d) {
                fallbacks_--;
                dropped(n, out, d.what);
            }
        }
    }

    void declareVar(const std::string& name, const std::string& type, const HxPtr& init, Out& out) {
        if (!init) {
            Sym& s = declare(name);
            applyType(s, type, nullptr);
            if (typeIsSprite(type)) s.spr = true;
            if (!missingClass(type).empty()) {
                s.dead = missingClass(type);
                return;
            }
            std::string zero = defaultOf(type);
            out.line("local " + s.lua + (zero.empty() ? "" : " = " + zero));
            return;
        }
        if (init->k == HxK::Null && looksSprite(name, type)) {
            Sym& s = declare(name);
            s.spr = true;
            out.line("local " + s.lua);
            return;
        }
        if (isCreation(init) || (init->k == HxK::New && lastSegment(init->s) == "FlxTimer") || isTagged(init)) {
            std::string lname = safe(name);
            if (kPsychApi.count(lname)) lname = "hx_" + lname;
            std::string tag;
            if (inCreate_ && loopDepth_ == 0 && !usedTags_.count(name) && isCreation(init)) {
                tag = luaStr(name);
                usedTags_.insert(name);
            } else {
                tag = isCreation(init) ? uidTag(name + "_") : "";
            }
            if (!tag.empty()) {
                emitPre("local " + lname + " = " + tag);
                wantTag_ = lname;
            } else {
                wantTag_ = "";
                counter_++;
                std::string prefix = init->k == HxK::New ? "hxTimer" : "hxTag";
                std::string base = prefix + "_" + uniq_ + "_" + std::to_string(counter_);
                std::string t = loopDepth_ > 0 || !inCreate_ ? uidTag(base + "_") : luaStr(base);
                emitPre("local " + lname + " = " + t);
                wantTag_ = lname;
            }
            Val v = ev(init);
            wantTag_.clear();
            Sym& s = declare(name);
            s.lua = lname;
            if (v.k == VK::Obj) {
                s.spr = true;
                s.text = v.text;
                s.hx = v.hx || heldCreation(init);
                s.shader = v.shader;
                std::string vt = tagExpr(v);
                if (vt != lname) out.line(lname + " = " + vt);
            } else {
                s.kind = v.tagKind;
                if (!v.none && rd(v) != lname) out.line(lname + " = " + rd(v));
            }
            return;
        }
        if (init->k == HxK::Func) {
            Sym& f = declare(name);
            out.line("local " + f.lua);
            out.line(f.lua + " = " + function(init->params, init->b, {}));
            return;
        }
        if (init->k == HxK::This && codename_ && !script_.hasClass && !self()) {
            declare(name).bound = std::make_shared<Val>(gameRoot());
            return;
        }
        Val v = ev(init);
        if (!v.dead.empty()) {
            noteDead(v.dead);
            declare(name).dead = v.dead;
            return;
        }
        if ((v.k == VK::Game && v.segs.empty()) || v.k == VK::Stage || (v.k == VK::Ns && v.cls != "song") || v.k == VK::Event ||
            ((v.k == VK::Obj || v.k == VK::Game || v.k == VK::Cls) && looksSprite(name, type) && !(v.k == VK::Obj && v.segs.size() == 1))) {
            declare(name).bound = std::make_shared<Val>(v);
            return;
        }
        if (v.k == VK::Obj && v.segs.size() > 1 && isObjectPath(v)) {
            declare(name).bound = std::make_shared<Val>(v);
            return;
        }
        Sym& s = declare(name);
        applyType(s, type, init);
        if (v.k == VK::Obj && v.segs.size() == 1) {
            s.spr = true;
            s.hx = v.hx;
            s.shader = v.shader;
            s.text = v.text;
            out.line("local " + s.lua + " = " + tagExpr(v));
            return;
        }
        if (v.k == VK::Lua && v.spr) s.spr = true;
        if (v.k == VK::Lua && !v.str && !v.isNum && !v.arr && !v.map && v.tagKind.empty() && v.path.empty() && looksSprite(name, type)) s.spr = s.hx = true;
        if (type.empty() && v.isNum) s.num = true;
        s.str = s.str || v.str;
        s.arr = s.arr || v.arr;
        s.map = s.map || v.map;
        s.sprArr = s.sprArr || v.sprArr;
        if (s.elem.empty()) s.elem = v.elem;
        if (!v.tagKind.empty()) s.kind = v.tagKind;
        if (v.none) {
            out.line("local " + s.lua);
            return;
        }
        out.line("local " + s.lua + " = " + rd(v));
    }

    static bool isObjectPath(const Val& v) {
        static const std::set<std::string> objects = {".animation", ".curAnim", ".scale", ".scrollFactor", ".offset", ".origin", ".velocity", ".acceleration",
            ".animation.curAnim", ".frames", ".members", ".colorTransform", ".anim"};
        const Seg& last = v.segs.back();
        return last.lit && objects.count(last.text) > 0;
    }

    bool isTagged(const HxPtr& init) {
        if (init->k != HxK::Call || init->a->k != HxK::Field) return false;
        const HxPtr& callee = init->a;
        if (isLoadedSound(init)) return false;
        if (callee->a->k == HxK::Ident && callee->a->s == "FlxTween") return callee->s != "cancelTweensOf" && callee->s != "completeTweensOf" && callee->s != "shake";
        if (callee->a->k == HxK::Ident && (callee->a->s == "FunkinSound" || callee->a->s == "FlxTimer")) return true;
        if (callee->a->k == HxK::Field && callee->a->s == "sound" && callee->s == "play") return true;
        return false;
    }

    void emit(const HxPtr& n, Out& out, bool last) {
        switch (n->k) {
            case HxK::Block: {
                if (n->list.empty()) return;
                out.open("do");
                pushScope();
                block(n->list, out);
                popScope();
                out.close();
                return;
            }
            case HxK::Var: {
                if (n->s == "function") {
                    Sym& s = declare(n->names[0]);
                    out.line("local " + s.lua);
                    const HxPtr& f = n->list[0];
                    out.line(s.lua + " = " + function(f->params, f->b, {}));
                    return;
                }
                for (size_t i = 0; i < n->names.size(); i++) declareVar(n->names[i], n->keys[i], n->list[i], out);
                return;
            }
            case HxK::Assign: {
                const HxPtr& target = n->a;
                if (n->b->k == HxK::Assign && pre_ && n->b->a->k != HxK::Index) {
                    HxPtr inner = n->b;
                    HxPtr source = inner->a;
                    if (inner->s == "=" && (inner->b->k == HxK::Int || inner->b->k == HxK::Float || inner->b->k == HxK::Str || (inner->b->k == HxK::Ident && inner->b->s != "_")))
                        source = inner->b;
                    HxPtr outer = std::make_shared<HxNode>(*n);
                    outer->b = source;
                    emit(inner, out, false);
                    std::vector<std::string> before = *pre_;
                    pre_->clear();
                    Out rest;
                    rest.depth = out.depth;
                    emit(outer, rest, false);
                    for (const std::string& l : *pre_) out.line(l);
                    out.append(rest);
                    *pre_ = before;
                    return;
                }
                std::string name;
                if (target->k == HxK::Ident) name = target->s;
                if (target->k == HxK::Field && target->a->k == HxK::This) name = target->s;
                bool fieldTarget = !name.empty() && !findSym(name) && fields_.count(name);
                Sym* local = !name.empty() ? findSym(name) : nullptr;
                if (n->s == "=" && (fieldTarget || local) && (isCreation(n->b) || isTagged(n->b) || (n->b->k == HxK::New && lastSegment(n->b->s) == "FlxTimer"))) {
                    Sym& s = fieldTarget ? fields_[name] : *local;
                    if (s.spr && s.lit) {
                        wantTag_ = s.lua;
                    } else {
                        std::string tag;
                        if (isCreation(n->b)) tag = fieldTarget && loopDepth_ == 0 ? luaStr(name) : uidTag(name + "_");
                        else {
                            counter_++;
                            std::string base = (n->b->k == HxK::New ? "hxTimer_" : "hxTag_") + uniq_ + "_" + std::to_string(counter_);
                            tag = loopDepth_ > 0 || !inCreate_ ? uidTag(base + "_") : luaStr(base);
                        }
                        emitPre(s.lua + " = " + tag);
                        wantTag_ = s.lua;
                    }
                    Val v = ev(n->b);
                    wantTag_.clear();
                    if (v.k == VK::Obj) {
                        s.spr = true;
                        s.hx = s.hx || v.hx;
                        s.shader = s.shader || v.shader;
                        s.text = s.text || v.text;
                    } else if (!v.tagKind.empty()) {
                        s.kind = v.tagKind;
                    }
                    return;
                }
                if (n->s == "=" && (n->b->k == HxK::Func || isMethodRef(n->b)) && n->a->k == HxK::Field && !luaTarget(n->a)) {
                    Val holder = n->a->a->k == HxK::This ? ident(n->a->s, n->line) : field(ev(n->a->a), n->a->s, n->line);
                    if (!holder.dead.empty()) throw Dropped{holder.dead};
                    if (holder.k == VK::Obj || holder.k == VK::Game || holder.k == VK::Cls) {
                        std::vector<std::pair<std::string, std::string>> bring;
                        std::set<std::string> imports;
                        std::string left = haxeOf(holder, bring, imports);
                        std::string right = haxeCallback(n->b, bring);
                        out.line(haxeRun(left + " = " + right + ";", bring, imports));
                        return;
                    }
                }
                Val value = ev(n->b);
                assignTo(n->a, n->s, value, out);
                return;
            }
            case HxK::Unop:
            case HxK::Postfix:
                if (n->s == "++" || n->s == "--") {
                    assignTo(n->a, n->s == "++" ? "+=" : "-=", numVal("1"), out);
                    return;
                }
                break;
            case HxK::If: {
                std::string cond = L(n->a);
                if (cond == "true" || cond == "false") {
                    HxPtr branch = cond == "true" ? n->b : n->c;
                    if (!branch) return;
                    if (branch->k == HxK::If) {
                        emit(branch, out, last);
                        return;
                    }
                    pushScope();
                    Out inner;
                    inner.depth = out.depth + 1;
                    body(branch, inner);
                    popScope();
                    bool locals = false;
                    for (const std::string& l : inner.lines) if (l.compare(static_cast<size_t>(inner.depth) * 2, 6, "local ") == 0) locals = true;
                    if (inner.lines.empty()) return;
                    if (locals || (!last && branchReturns(branch))) {
                        out.line("do");
                        out.append(inner);
                        out.line("end");
                    } else {
                        for (const std::string& l : inner.lines) out.lines.push_back(l.size() >= 2 ? l.substr(2) : l);
                    }
                    return;
                }
                size_t start = out.lines.size();
                out.open("if " + cond + " then");
                pushScope();
                body(n->b, out);
                popScope();
                HxPtr e = n->c;
                while (e && e->k == HxK::If) {
                    std::vector<std::string> pre;
                    auto* saved = pre_;
                    pre_ = &pre;
                    std::string c;
                    try {
                        c = L(e->a);
                    } catch (const Unsupported&) {
                        pre_ = saved;
                        break;
                    }
                    pre_ = saved;
                    if (!pre.empty()) break;
                    out.depth--;
                    out.open("elseif " + c + " then");
                    pushScope();
                    body(e->b, out);
                    popScope();
                    e = e->c;
                }
                if (e) {
                    out.depth--;
                    out.open("else");
                    pushScope();
                    body(e, out);
                    popScope();
                }
                out.close();
                if (out.lines.size() == start + 2 && pure(cond)) out.lines.resize(start);
                return;
            }
            case HxK::While: {
                std::vector<std::string> pre;
                auto* saved = pre_;
                pre_ = &pre;
                std::string cond = L(n->a);
                pre_ = saved;
                if (!pre.empty()) throw Unsupported{"this loop condition needs setup code"};
                out.open("while " + cond + " do");
                loopBody(n->b, out, nullptr);
                out.close();
                return;
            }
            case HxK::DoWhile: {
                out.open("repeat");
                loopBody(n->b, out, nullptr);
                std::vector<std::string> pre;
                auto* saved = pre_;
                pre_ = &pre;
                std::string cond = L(n->a, P_UN);
                pre_ = saved;
                if (!pre.empty()) throw Unsupported{"this loop condition needs setup code"};
                out.close("until not " + cond);
                return;
            }
            case HxK::For: {
                forLoop(n, out);
                return;
            }
            case HxK::Return: {
                std::string value;
                if (n->a) {
                    Val v = ev(n->a);
                    if (!v.none) value = rd(v);
                }
                if (inCallback_ && cancelable_) {
                    value = "hx_stop and Function_Stop or nil";
                    cancelUsed_ = true;
                }
                std::string text = "return" + (value.empty() ? "" : " " + value);
                out.line(last ? text : "do " + text + " end");
                return;
            }
            case HxK::Break:
                out.line(last ? "break" : "do break end");
                return;
            case HxK::Continue: {
                if (continueLabels_.empty()) throw Unsupported{"continue outside a loop"};
                continueUsed_.back() = true;
                out.line("goto " + continueLabels_.back());
                return;
            }
            case HxK::Throw:
                out.line("error(" + L(n->a) + ")");
                return;
            case HxK::Switch: {
                switchStatement(n, out);
                return;
            }
            case HxK::Try: {
                bool hasReturn = false;
                walk(n->b, [&](const HxPtr& x) {
                    if (x->k == HxK::Return) hasReturn = true;
                });
                if (hasReturn) throw Unsupported{"return inside try has no Lua equivalent"};
                std::string fn = function({}, n->b, {});
                if (n->catches.empty()) {
                    out.line("pcall(" + fn + ")");
                    return;
                }
                counter_++;
                std::string err = "hx_err" + std::to_string(counter_);
                out.line("local hx_ok" + std::to_string(counter_) + ", " + err + " = pcall(" + fn + ")");
                out.open("if not hx_ok" + std::to_string(counter_) + " then");
                pushScope();
                Sym& s = declare(n->catches[0].name);
                out.line("local " + s.lua + " = " + err);
                block(n->catches[0].body, out);
                popScope();
                out.close();
                return;
            }
            default:
                break;
        }
        Val v = ev(n);
        if (v.none) return;
        if (v.k == VK::Obj && v.segs.size() == 1) return;
        if (!v.dead.empty()) throw Dropped{v.dead};
        if (!v.tagKind.empty() && !v.call) return;
        if (v.k == VK::Lua && (v.lua == "false" || v.lua == "true" || v.lua == "nil")) return;
        if (!v.guard.empty()) {
            out.open("if " + v.guard + " ~= nil then");
            out.line(v.bare);
            out.close();
            return;
        }
        std::string code = rd(v);
        if (code.empty()) return;
        if (v.call && code[0] != '(') {
            out.line(code);
            return;
        }
        out.line("local _ = " + code);
    }

    static bool branchReturns(const HxPtr& n) {
        HxPtr tail = n;
        while (tail && tail->k == HxK::Block) {
            if (tail->list.empty()) return false;
            tail = tail->list.back();
        }
        return tail && (tail->k == HxK::Return || tail->k == HxK::Break || tail->k == HxK::Continue);
    }

    void body(const HxPtr& n, Out& out) {
        if (!n) return;
        if (n->k == HxK::Block) block(n->list, out);
        else statement(n, out, true);
    }

    void loopBody(const HxPtr& n, Out& out, const std::function<void()>& declareVars) {
        counter_++;
        std::string label = "hx_continue" + std::to_string(counter_);
        continueLabels_.push_back(label);
        continueUsed_.push_back(false);
        loopDepth_++;
        pushScope();
        if (declareVars) declareVars();
        Out inner;
        inner.depth = out.depth + 1;
        body(n, inner);
        popScope();
        loopDepth_--;
        bool used = continueUsed_.back();
        continueLabels_.pop_back();
        continueUsed_.pop_back();
        if (used) {
            out.open("do");
            out.append(inner);
            out.close();
            out.line("::" + label + "::");
        } else {
            for (const std::string& l : inner.lines) out.lines.push_back(l.size() >= 2 ? l.substr(2) : l);
        }
    }

    void forLoop(const HxPtr& n, Out& out) {
        const HxPtr& it = n->a;
        HxPtr range = it;
        while (range->k == HxK::Paren) range = range->a;
        if (n->names.size() == 1 && range->k == HxK::Binop && range->s == "...") {
            std::string from = L(range->a);
            std::string to = L(range->b, P_ADD);
            std::string var = safe(n->names[0]);
            out.open("for " + var + " = " + from + ", " + to + " - 1 do");
            loopBody(n->b, out, [&] {
                Sym& s = declare(n->names[0]);
                s.lua = var;
            });
            out.close();
            return;
        }
        if (n->names.size() == 2) {
            Val pairs = ev(it);
            if (!pairs.dead.empty()) throw Dropped{pairs.dead};
            std::string k = safe(n->names[0]);
            std::string v = safe(n->names[1]);
            if (pairs.k == VK::Obj || pairs.k == VK::Game || pairs.k == VK::Cls) {
                Val count = pairs;
                count.segs.push_back({true, ".length"});
                Val item = pairs;
                item.segs.push_back({true, "["});
                item.segs.push_back({false, k});
                item.segs.push_back({true, "]"});
                out.open("for " + k + " = 0, " + rd(count, P_ADD) + " - 1 do");
                loopBody(n->b, out, [&] {
                    Sym& index = declare(n->names[0]);
                    index.lua = k;
                    index.num = true;
                    declare(n->names[1]).bound = std::make_shared<Val>(item);
                });
                out.close();
                return;
            }
            std::string m = rd(pairs);
            if (pairs.arr) {
                counter_++;
                std::string raw = "hx_i" + std::to_string(counter_);
                out.open("for " + raw + ", " + v + " in ipairs(" + m + ") do");
                loopBody(n->b, out, [&] {
                    Sym& index = declare(n->names[0]);
                    index.lua = "(" + raw + " - 1)";
                    index.num = true;
                    Sym& item = declare(n->names[1]);
                    item.lua = v;
                    item.spr = pairs.sprArr;
                    item.str = pairs.elem == "str";
                    item.num = pairs.elem == "num";
                });
                out.close();
                return;
            }
            out.open("for " + k + ", " + v + " in pairs(" + m + ") do");
            loopBody(n->b, out, [&] {
                declare(n->names[0]).lua = k;
                declare(n->names[1]).lua = v;
            });
            out.close();
            return;
        }
        if (range->k == HxK::Call && range->a->k == HxK::Field && range->a->s == "keys" && range->list.empty()) {
            std::string m = L(range->a->a);
            std::string k = safe(n->names[0]);
            out.open("for " + k + " in pairs(" + m + ") do");
            loopBody(n->b, out, [&] { declare(n->names[0]).lua = k; });
            out.close();
            return;
        }
        Val coll = ev(it);
        if (!coll.dead.empty()) throw Dropped{coll.dead};
        if (coll.k == VK::Obj || coll.k == VK::Game || coll.k == VK::Cls) {
            if (coll.k == VK::Obj && coll.segs.size() == 1 && !coll.hx && coll.segs[0].lit && usedTags_.count(coll.segs[0].text)) throw Unsupported{"a sprite can't be looped over"};
            static const std::set<std::string> groups = {"notes", "strumLineNotes", "playerStrums", "opponentStrums", "grpNoteSplashes", "boyfriendGroup", "dadGroup",
                "gfGroup", "luaDebugGroup", "comboGroup", "uiGroup", "noteGroup"};
            Val list = coll;
            const Seg& tail = list.segs.back();
            if ((list.segs.size() == 1 && tail.lit && groups.count(tail.text)) || (coll.k == VK::Obj && coll.hx && coll.segs.size() == 1)) list.segs.push_back({true, ".members"});
            Val count = list;
            count.segs.push_back({true, ".length"});
            counter_++;
            std::string index = "hx_i" + std::to_string(counter_);
            Val item = list;
            item.segs.push_back({true, "["});
            item.segs.push_back({false, index});
            item.segs.push_back({true, "]"});
            out.open("for " + index + " = 0, " + rd(count, P_ADD) + " - 1 do");
            loopBody(n->b, out, [&] { declare(n->names[0]).bound = std::make_shared<Val>(item); });
            out.close();
            return;
        }
        if (coll.k != VK::Lua) throw Unsupported{"only Lua tables can be looped over in Lua"};
        std::string var = safe(n->names[0]);
        if (coll.map) {
            out.open("for _, " + var + " in pairs(" + rd(coll) + ") do");
        } else {
            out.open("for _, " + var + " in ipairs(" + rd(coll) + ") do");
        }
        bool spr = coll.sprArr || (!coll.str && looksSprite(n->names[0], ""));
        loopBody(n->b, out, [&] {
            Sym& s = declare(n->names[0]);
            s.lua = var;
            s.spr = spr;
            s.hx = spr && !coll.sprArr;
            if (!coll.elem.empty()) {
                s.spr = false;
                if (coll.elem == "str") s.str = true;
                else if (coll.elem == "num") s.num = true;
                else s.kind = coll.elem;
            }
        });
        out.close();
    }

    void switchStatement(const HxPtr& n, Out& out) {
        counter_++;
        std::string sw = "hx_sw" + std::to_string(counter_);
        out.line("local " + sw + " = " + L(n->a));
        bool first = true;
        const HxCase* fallbackCase = nullptr;
        for (const HxCase& c : n->cases) {
            if (isWildcard(c)) {
                fallbackCase = &c;
                continue;
            }
            std::string capture;
            pushScope();
            std::string cond = caseCondition(c, sw, capture);
            if (first) out.open("if " + cond + " then");
            else {
                out.depth--;
                out.open("elseif " + cond + " then");
            }
            first = false;
            block(c.body, out);
            popScope();
        }
        if (fallbackCase) {
            if (first) {
                out.open("do");
            } else {
                out.depth--;
                out.open("else");
            }
            pushScope();
            block(fallbackCase->body, out);
            popScope();
            first = false;
        }
        if (!first) out.close();
    }

    static const std::map<std::string, std::string>& hitFields() {
        static const std::map<std::string, std::string> fields = {{"healthChange", "hitHealth"}, {"healthGain", "hitHealth"}, {"animSuffix", "animSuffix"},
            {"animCancelled", "noAnimation"}, {"animationCancelled", "noAnimation"}};
        return fields;
    }

    static std::string noteField(const std::string& path) {
        static const std::set<std::string> fields = {"alpha", "visible", "angle", "antialiasing", "texture", "noAnimation", "noMissAnimation", "hitHealth", "missHealth",
            "ignoreNote", "blockHit", "lowPriority", "earlyHitMult", "lateHitMult", "color", "x", "y", "scale.x", "scale.y", "offset.x", "offset.y", "offsetX",
            "offsetY", "offsetAngle", "multAlpha", "multSpeed", "flipX", "flipY", "animSuffix", "gfNote", "hitCausesMiss", "wasGoodHit", "canBeHit", "tooLate",
            "copyX", "copyY", "copyAngle", "copyAlpha", "width", "height"};
        if (path.compare(0, 5, "note.") != 0) return "";
        std::string field = path.substr(5);
        if (field == "splash") return "noteSplashData.texture";
        return fields.count(field) ? field : "";
    }

    bool changesHit(const HxMember& m) {
        if (m.params.empty()) return false;
        const std::string& param = m.params[0].name;
        bool changes = false;
        bool judged = false;
        auto onEvent = [&](const HxPtr& n) { return n && n->k == HxK::Field && n->a && n->a->k == HxK::Ident && n->a->s == param; };
        for (const HxPtr& root : m.body) walk(root, [&](const HxPtr& n) {
            if (n->k == HxK::Assign && onEvent(n->a) && hitFields().count(n->a->s)) changes = true;
            static const std::set<std::string> stops = {"cancel", "cancelEvent", "preventDefault", "cancelAnim", "preventAnim"};
            if (n->k == HxK::Call && onEvent(n->a) && stops.count(n->a->s)) changes = true;
            if (onEvent(n) && (n->s == "judgement" || n->s == "rating" || n->s == "accuracy")) judged = true;
        });
        return changes && !judged;
    }

    std::vector<CbSpec> specsFor(const std::string& name, const HxMember& m) {
        static const std::vector<std::string> note = {"id", "direction", "noteType", "isSustainNote"};
        std::vector<CbSpec> out;
        bool early = changesHit(m);
        std::string goodHit = early ? "goodNoteHitPre" : "goodNoteHit";
        std::string dadHit = early ? "opponentNoteHitPre" : "opponentNoteHit";
        auto add = [&](const std::string& psych, std::vector<std::string> params, const std::string& event, bool cancel = false, int must = -1,
                       bool prepend = false) {
            CbSpec s;
            s.psych = psych;
            s.params = std::move(params);
            s.event = event;
            s.cancel = cancel;
            s.mustPress = must;
            s.prepend = prepend;
            out.push_back(s);
        };
        if (!codename_) {
            if (name == "onCreate" || name == "buildStage") add("onCreate", {}, "none");
            else if (name == "onUpdate") add("onUpdate", {"elapsed"}, "update");
            else if (name == "onBeatHit") add("onBeatHit", {}, "beat");
            else if (name == "onStepHit") add("onStepHit", {}, "beat");
            else if (name == "onAdd" && kind_ == "character") add("onCreatePost", {}, "none");
            else if (name == "onCountdownStart") add("onStartCountdown", {}, "none", true);
            else if (name == "onCountdownStep") add("onCountdownTick", {"counter"}, "countdown");
            else if (name == "onCountdownEnd") add("onSongStart", {}, "none", false, -1, true);
            else if (name == "onSongStart") add("onSongStart", {}, "none");
            else if (name == "onSongEnd") add("onEndSong", {}, "none", true);
            else if (name == "onPause") add("onPause", {}, "none", true);
            else if (name == "onResume") add("onResume", {}, "none");
            else if (name == "onGameOver") add("onGameOver", {}, "none", true);
            else if (name == "onDestroy") add("onDestroy", {}, "none");
            else if (name == "onNoteHit") {
                add(goodHit, note, "note", early, 1);
                add(dadHit, note, "note", early, 0);
            } else if (name == "onNoteMiss") add("noteMiss", note, "note", false, 1);
            else if (name == "onNoteIncoming") add("onSpawnNote", note, "note", false, -2);
            else if (name == "onNoteGhostMiss") add("noteMissPress", {"direction"}, "ghost");
            else if (name == "onSongEvent") add("onEvent", {"name", "value1", "value2", "strumTime"}, "event");
            else if (name == "handleEvent" && kind_ == "event") add("onEvent", {"name", "value1", "value2", "strumTime"}, "handle");
        } else {
            if (name == "create") add("onCreate", {}, "none");
            else if (name == "postCreate") add("onCreatePost", {}, "none");
            else if (name == "update") add("onUpdate", {"elapsed"}, "param:elapsed");
            else if (name == "postUpdate") add("onUpdatePost", {"elapsed"}, "param:elapsed");
            else if (name == "beatHit") add("onBeatHit", {}, "param:curBeat");
            else if (name == "stepHit") add("onStepHit", {}, "param:curStep");
            else if (name == "measureHit" || name == "sectionHit") add("onSectionHit", {}, "param:curSection");
            else if (name == "onSongStart") add("onSongStart", {}, "none");
            else if (name == "onSongEnd") add("onEndSong", {}, "none", true);
            else if (name == "onStartCountdown") add("onStartCountdown", {}, "none", true);
            else if (name == "onCountdown") add("onCountdownTick", {"counter"}, "countdown");
            else if (name == "onPlayerHit") add(goodHit, note, "note", early, 1);
            else if (name == "onDadHit") add(dadHit, note, "note", early, 0);
            else if (name == "onNoteHit") {
                add(goodHit, note, "note", early, 1);
                add(dadHit, note, "note", early, 0);
            } else if (name == "onPlayerMiss") add("noteMiss", note, "note", false, 1);
            else if (name == "onNoteCreation" || name == "onPostNoteCreation") add("onSpawnNote", note, "note", false, -2);
            else if (name == "onEvent") add("onEvent", {"name", "value1", "value2", "strumTime"}, "event");
            else if (name == "onGamePause" || name == "onPause") add("onPause", {}, "none", true);
            else if (name == "onGameOver") add("onGameOver", {}, "none", true);
            else if (name == "destroy") add("onDestroy", {}, "none");
            else if (name == "onSubstateOpen" || name == "onFocus" || name == "onFocusLost" || name == "draw" || name == "postDraw") {
                issue(m.line, "Codename callback " + name + " has no Psych equivalent and was dropped.");
                add("", {}, "drop");
            }
        }
        return out;
    }

    void setupEvent(const CbSpec& spec) {
        eventMap_.clear();
        eventKind_ = spec.event;
        eventCall_ = spec.psych;
        mustPress_ = spec.mustPress;
        std::string must = spec.mustPress == 1 ? "true" : spec.mustPress == 0 ? "false" : "getPropertyFromGroup('notes', id, 'mustPress')";
        std::string strum = "getPropertyFromGroup('notes', id, 'strumTime')";
        if (spec.event == "update") eventMap_ = {{"elapsed", "elapsed"}};
        if (spec.event == "beat") eventMap_ = {{"beat", "curBeat"}, {"step", "curStep"}};
        if (spec.event == "countdown") eventMap_ = {{"step", "counter"}, {"swagCounter", "counter"}};
        if (spec.event == "ghost") eventMap_ = {{"dir", "direction"}, {"direction", "direction"}, {"healthChange", "-getProperty('pressMissDamage')"}};
        if (spec.event == "note") {
            eventMap_ = {{"note.noteData.getDirection()", "direction"}, {"note.direction", "direction"}, {"note.noteData.data", "direction"},
                {"note.noteData", codename_ ? "direction" : "direction"}, {"direction", "direction"}, {"note.strumID", "direction"},
                {"note.noteData.kind", "noteType"}, {"note.kind", "noteType"}, {"note.noteType", "noteType"}, {"noteType", "noteType"},
                {"note.noteData.getMustHitNote()", must}, {"note.mustPress", must}, {"note.mustHit", must}, {"player", must},
                {"note.noteData.time", strum}, {"note.strumTime", strum}, {"note.isHoldNote", "isSustainNote"},
                {"note.isSustainNote", "isSustainNote"}, {"note.noteData.length", "getPropertyFromGroup('notes', id, 'sustainLength')"},
                {"note.sustainLength", "getPropertyFromGroup('notes', id, 'sustainLength')"}, {"isComboBreak", "false"},
                {"judgement", "getPropertyFromGroup('notes', id, 'rating')"}, {"rating", "getPropertyFromGroup('notes', id, 'rating')"},
                {"note.noteData.getDirectionName()", "({'left', 'down', 'up', 'right'})[direction + 1]"}};
        }
        if (spec.event == "event") {
            eventMap_ = {{"eventData.eventKind", "name"}, {"eventData.event", "name"}, {"eventData.time", "strumTime"}, {"eventData.value", "value1"},
                {"event.name", "name"}, {"event.time", "strumTime"}, {"event.params[0]", "value1"}, {"event.params[1]", "value2"},
                {"event.params[2]", "nil"}, {"name", "name"}};
        }
        if (spec.event == "handle") eventMap_ = {{"eventKind", "name"}, {"time", "strumTime"}, {"value", "value1"}};
    }

    void build() {
        std::vector<const HxMember*> members;
        for (const HxMember& m : script_.members) members.push_back(&m);
        for (const HxMember* mp : members) {
            const HxMember& m = *mp;
            if (!m.isFunction) continue;
            if (m.name == "new" || m.name == "getTitle" || m.name == "getEventSchema") continue;
            if (!codename_ && (m.name == "queryAssets" || m.name == "fetchAssetPaths")) continue;
            if (self() && !codename_ && (m.name == "onAnimationFinished" || m.name == "onAnimationFrame") && !onlySuper(m) && !m.body.empty()) {
                animations_.push_back(m.name);
                helperMethod(m);
                continue;
            }
            std::vector<CbSpec> specs = specsFor(m.name, m);
            if (!specs.empty()) {
                for (const CbSpec& spec : specs) {
                    if (spec.event == "drop") continue;
                    callbackBody(m, spec);
                }
                continue;
            }
            if (!codename_ && kVSliceCallbacks.count(m.name)) {
                if (m.name != "onSongRetry" && !onlySuper(m)) issue(m.line, "V-Slice callback " + m.name + " has no Psych equivalent and was dropped.");
                continue;
            }
            helperMethod(m);
        }
        std::vector<std::string> createHead;
        Out init;
        init.depth = 1;
        pushScope();
        inCreate_ = true;
        inCallback_ = true;
        for (const std::string& name : fieldOrder_) {
            const HxMember* member = nullptr;
            for (const HxMember& m : script_.members) if (!m.isFunction && m.name == name) member = &m;
            if (member && !member->value && fields_[name].dead.empty() && !defaultOf(member->type).empty()) fieldInit_[name] = defaultOf(member->type);
            if (!member || !member->value || !fields_[name].dead.empty()) continue;
            if (isConstant(member->value)) {
                std::vector<std::string> pre;
                pre_ = &pre;
                try {
                    fieldInit_[name] = L(member->value);
                    pre_ = nullptr;
                    continue;
                } catch (const Unsupported&) {
                } catch (const Dropped&) {
                }
                pre_ = nullptr;
            }
            HxPtr assign = std::make_shared<HxNode>();
            assign->k = HxK::Assign;
            assign->s = "=";
            assign->line = member->line;
            assign->start = member->value->start;
            assign->end = member->value->end;
            HxPtr target = std::make_shared<HxNode>();
            target->k = HxK::Ident;
            target->s = name;
            target->line = member->line;
            assign->a = target;
            assign->b = member->value;
            statement(assign, init, false);
        }
        for (const HxMember& m : script_.members) {
            if (m.name != "new" || !m.isFunction) continue;
            for (const HxPtr& s : m.body) {
                if (s->k == HxK::Call && s->a && s->a->k == HxK::Super) continue;
                statement(s, init, false);
            }
        }
        for (const HxPtr& s : script_.topLevel) statement(s, init, false);
        inCreate_ = false;
        inCallback_ = false;
        popScope();
        for (const std::string& name : animations_) {
            std::string field = name == "onAnimationFinished" ? "finishCallback" : "callback";
            init.line(haxeRun("LuaUtils.getObjectDirectly(hx_self).animation." + field + " = " + bridgedMethod(name) + ";", {{"hx_self", "hx_self"}}, {"psychlua.LuaUtils"}));
        }
        if (!init.lines.empty() || usesSelf_ || self()) {
            Callback& cb = callbackFor("onCreate", {});
            std::vector<std::string> lines;
            if (self()) {
                usesSelf_ = true;
                lines.push_back("  hx_self = 'boyfriend'");
                lines.push_back("  if getProperty('dad.curCharacter') == " + luaStr(targetId_) + " then");
                lines.push_back("    hx_self = 'dad'");
                lines.push_back("  elseif getProperty('gf.curCharacter') == " + luaStr(targetId_) + " then");
                lines.push_back("    hx_self = 'gf'");
                lines.push_back("  end");
            }
            for (const std::string& l : init.lines) lines.push_back(l);
            cb.bodies.insert(cb.bodies.begin(), lines);
        }
    }

    static bool onlySuper(const HxMember& m) {
        for (const HxPtr& s : m.body) {
            if (s->k == HxK::Call && s->a && s->a->k == HxK::Field && s->a->a->k == HxK::Super) continue;
            if (s->k == HxK::Return && (!s->a || (s->a->k == HxK::Call && s->a->a->k == HxK::Field && s->a->a->a->k == HxK::Super))) continue;
            return false;
        }
        return true;
    }

    bool isConstant(const HxPtr& n) {
        bool ok = true;
        walk(n, [&](const HxPtr& x) {
            switch (x->k) {
                case HxK::Null: case HxK::True: case HxK::False: case HxK::Int: case HxK::Float: case HxK::ArrayLit: case HxK::MapLit:
                case HxK::ObjLit: case HxK::Paren: case HxK::Unop: case HxK::Binop:
                    break;
                case HxK::Str:
                    if (!x->parts.empty()) ok = false;
                    break;
                case HxK::New:
                    if (lastSegment(x->s) != "Map" && lastSegment(x->s) != "StringMap" && lastSegment(x->s) != "IntMap" && lastSegment(x->s) != "Array") ok = false;
                    break;
                default:
                    ok = false;
            }
        });
        return ok;
    }

    Callback& callbackFor(const std::string& name, const std::vector<std::string>& params) {
        auto it = callbacks_.find(name);
        if (it != callbacks_.end()) return it->second;
        Callback& cb = callbacks_[name];
        cb.name = name;
        cb.params = params;
        order_.push_back(name);
        return cb;
    }

    void callbackBody(const HxMember& m, const CbSpec& spec) {
        setupEvent(spec);
        cancelable_ = spec.cancel;
        cancelUsed_ = false;
        inCallback_ = true;
        inCreate_ = spec.psych == "onCreate" || spec.psych == "onCreatePost";
        pushScope();
        if (!m.params.empty()) {
            const std::string& p = m.params[0].name;
            Sym& s = scopes_.back()[p];
            s = Sym();
            if (spec.event.compare(0, 6, "param:") == 0) {
                s.lua = spec.event.substr(6);
            } else {
                s.kind = "event";
            }
        }
        Out o;
        o.depth = 1;
        if (spec.event == "note" && (kind_ == "notekind" || !opt_.noteType.empty()))
            o.line("if noteType ~= " + luaStr(opt_.noteType.empty() ? targetId_ : opt_.noteType) + " then return end");
        if (spec.event == "event" && !opt_.eventName.empty()) o.line("if name ~= " + luaStr(opt_.eventName) + " then return end");
        if (spec.event == "handle") o.line("if name ~= " + luaStr(targetId_) + " then return end");
        layered_ = false;
        block(m.body, o);
        popScope();
        if (layered_ && kind_ == "stage" && spec.psych == "onCreate" && (o.lines.empty() || o.lines.back().find("hx_refresh()") == std::string::npos))
            o.line("hx_refresh()");
        std::vector<std::string> lines;
        if (cancelUsed_) lines.push_back("  local hx_stop = false");
        for (const std::string& l : o.lines) lines.push_back(l);
        if (cancelUsed_) {
            bool endsWithReturn = !lines.empty() && lines.back().find("return hx_stop") != std::string::npos;
            if (!endsWithReturn) lines.push_back("  if hx_stop then return Function_Stop end");
        }
        Callback& cb = callbackFor(spec.psych, spec.params);
        if (spec.prepend) cb.bodies.insert(cb.bodies.begin(), lines);
        else cb.bodies.push_back(lines);
        inCallback_ = false;
        inCreate_ = false;
        cancelable_ = false;
        eventMap_.clear();
        eventKind_.clear();
    }

    void helperMethod(const HxMember& m) {
        std::string name = methods_[m.name];
        std::string fn = function(m.params, [&] {
            HxPtr b = std::make_shared<HxNode>();
            b->k = HxK::Block;
            b->list = m.body;
            return b;
        }(), {});
        methodText_.push_back(name + " = " + fn);
    }

    std::string helperSource(const std::string& name) {
        static const std::map<std::string, std::string> code = {
            {"hx_add", "local function hx_add(a, b)\n  if type(a) == 'string' or type(b) == 'string' then return tostring(a) .. tostring(b) end\n  return a + b\nend"},
            {"hx_uid", "local hx_count = 0\nlocal function hx_uid()\n  hx_count = hx_count + 1\n  return hx_count\nend"},
            {"hx_int", "local function hx_int(x)\n  if x >= 0 then return math.floor(x) end\n  return math.ceil(x)\nend"},
            {"hx_indexOf", "local function hx_indexOf(a, x)\n  if type(a) == 'string' then\n    local i = string.find(a, x, 1, true)\n    return i and i - 1 or -1\n  end\n  for i = 1, #a do\n    if a[i] == x then return i - 1 end\n  end\n  return -1\nend"},
            {"hx_lastIndexOf", "local function hx_lastIndexOf(a, x)\n  if type(a) == 'string' then\n    local last = -1\n    local i = string.find(a, x, 1, true)\n    while i do\n      last = i - 1\n      i = string.find(a, x, i + 1, true)\n    end\n    return last\n  end\n  for i = #a, 1, -1 do\n    if a[i] == x then return i - 1 end\n  end\n  return -1\nend"},
            {"hx_contains", "local function hx_contains(a, x)\n  return hx_indexOf(a, x) >= 0\nend"},
            {"hx_remove", "local function hx_remove(a, x)\n  for i = 1, #a do\n    if a[i] == x then\n      table.remove(a, i)\n      return true\n    end\n  end\n  return false\nend"},
            {"hx_split", "local function hx_split(s, sep)\n  local out = {}\n  if sep == '' then\n    for i = 1, #s do out[#out + 1] = string.sub(s, i, i) end\n    return out\n  end\n  local start = 1\n  while true do\n    local i, j = string.find(s, sep, start, true)\n    if not i then\n      out[#out + 1] = string.sub(s, start)\n      return out\n    end\n    out[#out + 1] = string.sub(s, start, i - 1)\n    start = j + 1\n  end\nend"},
            {"hx_substr", "local function hx_substr(s, pos, len)\n  if pos < 0 then pos = math.max(#s + pos, 0) end\n  if len == nil then return string.sub(s, pos + 1) end\n  if len < 0 then return string.sub(s, pos + 1, #s + len) end\n  return string.sub(s, pos + 1, pos + len)\nend"},
            {"hx_substring", "local function hx_substring(s, a, b)\n  if b == nil then b = #s end\n  a = math.max(a, 0)\n  b = math.max(b, 0)\n  if a > b then a, b = b, a end\n  return string.sub(s, a + 1, b)\nend"},
            {"hx_replace", "local function hx_replace(s, from, to)\n  if from == '' then return s end\n  local out = ''\n  local start = 1\n  while true do\n    local i, j = string.find(s, from, start, true)\n    if not i then return out .. string.sub(s, start) end\n    out = out .. string.sub(s, start, i - 1) .. to\n    start = j + 1\n  end\nend"},
            {"hx_trim", "local function hx_trim(s)\n  return (string.gsub(s, '^%s*(.-)%s*$', '%1'))\nend"},
            {"hx_ltrim", "local function hx_ltrim(s)\n  return (string.gsub(s, '^%s*', ''))\nend"},
            {"hx_rtrim", "local function hx_rtrim(s)\n  return (string.gsub(s, '%s*$', ''))\nend"},
            {"hx_startsWith", "local function hx_startsWith(s, p)\n  return string.sub(s, 1, #p) == p\nend"},
            {"hx_endsWith", "local function hx_endsWith(s, p)\n  return p == '' or string.sub(s, -#p) == p\nend"},
            {"hx_lpad", "local function hx_lpad(s, c, l)\n  while #s < l do s = c .. s end\n  return s\nend"},
            {"hx_rpad", "local function hx_rpad(s, c, l)\n  while #s < l do s = s .. c end\n  return s\nend"},
            {"hx_copy", "local function hx_copy(a)\n  local out = {}\n  for k, v in pairs(a) do out[k] = v end\n  return out\nend"},
            {"hx_concat", "local function hx_concat(a, b)\n  local out = {}\n  for i = 1, #a do out[#out + 1] = a[i] end\n  for i = 1, #b do out[#out + 1] = b[i] end\n  return out\nend"},
            {"hx_slice", "local function hx_slice(a, s, e)\n  local out = {}\n  if e == nil then e = #a end\n  if s < 0 then s = #a + s end\n  if e < 0 then e = #a + e end\n  for i = s + 1, e do out[#out + 1] = a[i] end\n  return out\nend"},
            {"hx_splice", "local function hx_splice(a, pos, len)\n  local out = {}\n  if pos < 0 then pos = #a + pos end\n  for _ = 1, len do\n    if a[pos + 1] == nil then break end\n    out[#out + 1] = table.remove(a, pos + 1)\n  end\n  return out\nend"},
            {"hx_reverse", "local function hx_reverse(a)\n  local n = #a\n  for i = 1, math.floor(n / 2) do a[i], a[n - i + 1] = a[n - i + 1], a[i] end\nend"},
            {"hx_filter", "local function hx_filter(a, f)\n  local out = {}\n  for i = 1, #a do\n    if f(a[i]) then out[#out + 1] = a[i] end\n  end\n  return out\nend"},
            {"hx_map", "local function hx_map(a, f)\n  local out = {}\n  for i = 1, #a do out[i] = f(a[i]) end\n  return out\nend"},
            {"hx_hex", "local function hx_hex(c)\n  if type(c) == 'string' then return (string.gsub(c, '^#', '')) end\n  return string.format('%06X', c % 16777216)\nend"},
            {"hx_rgb", "local function hx_rgb(r, g, b, a)\n  return getColorFromHex(string.format('%02X%02X%02X', math.floor(r), math.floor(g), math.floor(b)))\nend"},
            {"hx_coalesce", "local function hx_coalesce(a, b)\n  if a == nil then return b end\n  return a\nend"},
            {"hx_bound", "local function hx_bound(v, lo, hi)\n  if lo ~= nil and v < lo then v = lo end\n  if hi ~= nil and v > hi then v = hi end\n  return v\nend"},
            {"hx_roundDecimal", "local function hx_roundDecimal(v, p)\n  local m = 10 ^ p\n  return math.floor(v * m + 0.5) / m\nend"},
            {"hx_remap", "local function hx_remap(v, a1, b1, a2, b2)\n  return a2 + (v - a1) * (b2 - a2) / (b1 - a1)\nend"},
            {"hx_keys", "local function hx_keys(t)\n  local out = {}\n  for k in pairs(t) do out[#out + 1] = k end\n  return out\nend"},
            {"hx_clear", "local function hx_clear(t)\n  for k in pairs(t) do t[k] = nil end\nend"},
            {"hx_set", "local function hx_set(t, k, v)\n  t[k] = v\nend"},
            {"hx_exists", "local function hx_exists(tag)\n  return tag ~= nil and (luaSpriteExists(tag) or luaTextExists(tag) or getProperty(tag .. '.alive') ~= nil\n    or runHaxeCode('getVar(hx_tag) != null', {hx_tag = tag}) == true)\nend"},
            {"hx_parseInt", "local function hx_parseInt(x)\n  if type(x) == 'number' then return hx_int(x) end\n  local text = string.match(tostring(x), '^%s*([-+]?0[xX]%x+)') or string.match(tostring(x), '^%s*([-+]?%d+)')\n  return tonumber(text)\nend"},
            {"hx_fpsLerp", "local function hx_fpsLerp(a, b, ratio)\n  local t = ratio * 60 * getPropertyFromClass('flixel.FlxG', 'elapsed')\n  return a + (b - a) * math.max(0, math.min(1, t))\nend"},
            {"hx_cameraLerp", "local function hx_cameraLerp(ratio)\n  return ratio * 60 * getPropertyFromClass('flixel.FlxG', 'elapsed')\nend"},
            {"hx_coolLerp", "local function hx_coolLerp(a, b, ratio)\n  return a + (b - a) * ratio * 60 * getPropertyFromClass('flixel.FlxG', 'elapsed')\nend"},
            {"hx_smoothLerpDecay", "local function hx_smoothLerpDecay(a, b, elapsed, halfLife)\n  return b + (a - b) * 2 ^ (-elapsed / halfLife)\nend"},
            {"hx_smoothLerpPrecision", "local function hx_smoothLerpPrecision(a, b, elapsed, duration, precision)\n  return b + (a - b) * (precision or 0.01) ^ (elapsed / duration)\nend"},
            {"hx_smoothLerp", "local function hx_smoothLerp(a, b, elapsed, duration, precision)\n  return b + (a - b) * (precision or 0.01) ^ (elapsed / duration)\nend"},
            {"hx_cancelTween", "local function hx_cancelTween(tag)\n  if tag == nil then return end\n  cancelTween(tag)\n  callMethod(tag .. '.cancel', {''})\nend"},
            {"hx_refresh", "local function hx_refresh()\n  local items = {}\n  for tag, z in pairs(hx_z) do\n    local order = getObjectOrder(tag)\n    if order ~= nil and order >= 0 then items[#items + 1] = {tag = tag, z = z, order = order} end\n  end\n  table.sort(items, function(a, b) return a.order < b.order end)\n  local slots, now, wanted = {}, {}, {}\n  for i, item in ipairs(items) do\n    slots[i] = item.order\n    now[i] = item\n    wanted[i] = item\n  end\n  table.sort(wanted, function(a, b)\n    if a.z ~= b.z then return a.z < b.z end\n    return a.order < b.order\n  end)\n  for i, item in ipairs(wanted) do\n    if now[i] ~= item then\n      local other = i\n      while now[other] ~= item do other = other + 1 end\n      local moved = now[i]\n      setObjectOrder(item.tag, slots[i])\n      setObjectOrder(moved.tag, slots[other])\n      now[i], now[other] = item, moved\n    end\n  end\nend"},
            {"hx_cameraPoint", "local function hx_cameraPoint(tag)\n  local player = getProperty(tag .. '.isPlayer') == true\n  local x = getMidpointX(tag) + (player and -100 or 150)\n  local offset = getProperty(tag .. '.cameraPosition[0]') or 0\n  return {x = player and x - offset or x + offset, y = getMidpointY(tag) - 100 + (getProperty(tag .. '.cameraPosition[1]') or 0)}\nend"},
            {"hx_characterType", "local function hx_characterType(tag)\n  if tag == 'boyfriend' then return 'BF' end\n  if tag == 'gf' then return 'GF' end\n  return tag == 'dad' and 'DAD' or 'OTHER'\nend"},
            {"hx_variation", "local function hx_variation()\n  local name = string.lower(songName or '')\n  local difficulty = string.lower(difficultyName or '')\n  if string.find(name, 'pico', 1, true) then return 'pico' end\n  if difficulty == 'erect' or difficulty == 'nightmare' or string.find(name, 'erect', 1, true) then return 'erect' end\n  return 'default'\nend"},
            {"hx_sing", "local function hx_sing(direction, miss, suffix)\n  local names = {[0] = 'LEFT', 'DOWN', 'UP', 'RIGHT'}\n  local name = 'sing' .. names[tonumber(direction) % 4]\n  if miss then name = name .. 'miss' end\n  if suffix ~= nil and suffix ~= '' then name = name .. '-' .. suffix end\n  return name\nend"},
            {"hx_moveStrums", "local function hx_moveStrums(group, field, value)\n  for i = 0, getProperty(group .. '.length') - 1 do\n    setPropertyFromGroup(group, i, field, field == 'x' and value + i * 112 or value)\n  end\nend"},
            {"hx_mapRemove", "local function hx_mapRemove(t, k)\n  local had = t[k] ~= nil\n  t[k] = nil\n  return had\nend"}};
        auto it = code.find(name);
        return it == code.end() ? "" : it->second;
    }

    static std::string adjustColorSource() {
        return "local hx_adjustColor = [[\n#pragma header\nuniform float hue;\nuniform float saturation;\nuniform float brightness;\nuniform float contrast;\n\n"
            "vec3 spin(vec3 color, float angle) {\n  vec3 axis = vec3(0.57735027);\n  float c = cos(angle);\n"
            "  return color * c + cross(axis, color) * sin(angle) + axis * dot(axis, color) * (1.0 - c);\n}\n\n"
            "void main() {\n  vec4 pixel = flixel_texture2D(bitmap, openfl_TextureCoordv);\n  if (pixel.a > 0.0) {\n"
            "    vec3 color = clamp(pixel.rgb / pixel.a + brightness / 255.0, 0.0, 1.0);\n    color = clamp(spin(color, radians(hue)), 0.0, 1.0);\n"
            "    float amount = contrast / 100.0;\n    float gain = amount > 0.0 ? 1.0 + 10.0 * (exp(4.76 * amount) - 1.0) / 115.75 : 1.0 + amount;\n"
            "    color = clamp((color - 0.5) * gain + 0.5, 0.0, 1.0);\n    float level = saturation / 100.0;\n"
            "    color = mix(vec3(dot(color, vec3(0.3086, 0.6094, 0.082))), color, level > 0.0 ? 1.0 + 3.0 * level : 1.0 + level);\n"
            "    pixel.rgb = clamp(color, 0.0, 1.0) * pixel.a;\n  }\n  gl_FragColor = pixel;\n}\n]]";
    }

    void reportDead() {
        for (const auto& use : deadUses_) {
            const std::string& what = use.first;
            bool plain = what.compare(0, 6, "event.") == 0 || what.compare(0, 4, "the ") == 0 || (what.size() > 2 && what.compare(what.size() - 2, 2, "()") == 0);
            std::string text = what + (plain ? " has no Psych equivalent" : " doesn't exist in Psych") + "; " + std::to_string(use.second) +
                (use.second == 1 ? " statement that uses it was removed." : " statements that use it were removed.");
            issues_.push_back({std::atoi(deadWhy_[what].c_str()), text});
        }
        std::stable_sort(issues_.begin(), issues_.end(), [](const Issue& a, const Issue& b) { return a.line < b.line; });
    }

    std::string assemble() {
        std::vector<std::string> out;
        auto push = [&](const std::string& text) {
            size_t start = 0;
            for (;;) {
                size_t nl = text.find('\n', start);
                out.push_back(text.substr(start, nl == std::string::npos ? std::string::npos : nl - start));
                if (nl == std::string::npos) break;
                start = nl + 1;
            }
        };
        bool locals = fieldOrder_.size() < 150;
        bool anyField = false;
        if (usesSelf_) {
            push("local hx_self = 'boyfriend'");
            anyField = true;
        }
        for (const std::string& name : fieldOrder_) {
            const Sym& s = fields_[name];
            if ((s.spr && s.lit) || !s.dead.empty()) continue;
            auto init = fieldInit_.find(name);
            std::string line = (locals ? "local " : "") + s.lua;
            if (init != fieldInit_.end()) line += " = " + init->second;
            else if (!locals) line += " = nil";
            push(line);
            anyField = true;
        }
        if (tweens_) {
            push("local hx_tweens = {}");
            anyField = true;
        }
        if (timers_) {
            push("local hx_timers = {}");
            anyField = true;
        }
        if (shaderTweens_) helpers_.insert("hx_cancelTween");
        auto table = [&](bool used, const std::string& name) {
            if (!used) return;
            push("local " + name + " = {}");
            anyField = true;
        };
        table(tweenUpdates_, "hx_tweenUpdates");
        table(tweenStarts_, "hx_tweenStarts");
        table(shaderTweens_, "hx_shaderTweens");
        table(sounds_, "hx_sounds");
        table(bridge_, "hx_calls");
        if (helpers_.count("hx_refresh")) {
            std::map<std::string, int> layers = opt_.layers;
            if (layers.empty()) layers = {{"gfGroup", 100}, {"dadGroup", 200}, {"boyfriendGroup", 300}};
            std::string text;
            for (const auto& layer : layers) text += (text.empty() ? "" : ", ") + (isIdent(layer.first) && !kLuaKeywords.count(layer.first) ? layer.first : "[" + luaStr(layer.first) + "]") + " = " + std::to_string(layer.second);
            push("local hx_z = {" + text + "}");
            anyField = true;
        }
        if (adjust_) {
            push(adjustColorSource());
            anyField = true;
        }
        std::vector<std::string> helperOrder = {"hx_uid", "hx_add", "hx_int", "hx_indexOf", "hx_lastIndexOf", "hx_contains", "hx_remove", "hx_split",
            "hx_substr", "hx_substring", "hx_replace", "hx_trim", "hx_ltrim", "hx_rtrim", "hx_startsWith", "hx_endsWith", "hx_lpad", "hx_rpad",
            "hx_copy", "hx_concat", "hx_slice", "hx_splice", "hx_reverse", "hx_filter", "hx_map", "hx_hex", "hx_rgb", "hx_coalesce", "hx_bound",
            "hx_roundDecimal", "hx_remap", "hx_keys", "hx_clear", "hx_set", "hx_mapRemove", "hx_exists", "hx_parseInt", "hx_fpsLerp", "hx_cameraLerp",
            "hx_coolLerp", "hx_smoothLerpDecay", "hx_smoothLerpPrecision", "hx_smoothLerp", "hx_cancelTween", "hx_refresh", "hx_cameraPoint", "hx_characterType", "hx_variation", "hx_sing", "hx_moveStrums"};
        bool anyHelper = false;
        for (const std::string& h : helperOrder) {
            if (!helpers_.count(h)) continue;
            if (!anyHelper && anyField) out.emplace_back();
            if (anyHelper) out.emplace_back();
            push(helperSource(h));
            anyHelper = true;
        }
        if (numTweens_) {
            if (anyField || anyHelper) out.emplace_back();
            push("local function hx_numTween(tag, from, to, time, options, apply)\n  makeLuaSprite(tag .. 'Value', '', from, 0)\n  hx_tweenUpdates[tag] = function()\n    if apply ~= nil then apply(getProperty(tag .. 'Value.x')) end\n  end\n  options.onUpdate = 'hxTweenUpdate_" + uniq_ + "'\n  startTween(tag, tag .. 'Value', {x = to}, time, options)\nend");
            anyHelper = true;
        }
        if (shaderTweens_) {
            out.emplace_back();
            push("local function hx_shaderTween(tag, shader, values, time, options)\n  for name, to in pairs(values) do\n    local id = tag .. '_' .. name\n    local copy = {}\n    for key, value in pairs(options) do copy[key] = value end\n    hx_shaderTweens[id] = shader\n    hx_numTween(id, callMethod(shader .. '.getFloat', {name}) or 0, to, time, copy, function(value)\n      callMethod(shader .. '.setFloat', {name, value})\n    end)\n  end\n" +
                 std::string(tweens_ ? "  if hx_tweens[tag] ~= nil then\n    hx_shaderTweens[tag] = shader\n    options.onComplete = 'hxTweenDone_" + uniq_ + "'\n    hx_numTween(tag, 0, 1, time, options)\n  end\n" : "") +
                 "end\n\nlocal function hx_cancelShaderTweens(shader)\n  for id, owner in pairs(hx_shaderTweens) do\n    if owner == shader then\n      hx_cancelTween(id)\n      hx_shaderTweens[id] = nil\n    end\n  end\nend");
            anyHelper = true;
        }
        if (!methodText_.empty()) {
            if (anyField || anyHelper) out.emplace_back();
            std::string names;
            for (const auto& m : methods_) {
                bool emitted = false;
                for (const std::string& t : methodText_) if (t.compare(0, m.second.size() + 3, m.second + " = ") == 0) emitted = true;
                if (!emitted) continue;
                if (!names.empty()) names += ", ";
                names += m.second;
            }
            push("local " + names);
            for (const std::string& t : methodText_) {
                out.emplace_back();
                push(t);
            }
        }
        if (!registered_.empty()) {
            out.emplace_back();
            for (const std::string& name : registered_) push("hx_calls[" + luaStr(name) + "] = " + methods_[name]);
        }
        for (const std::string& name : order_) {
            const Callback& cb = callbacks_[name];
            if (!out.empty()) out.emplace_back();
            std::string params;
            for (size_t i = 0; i < cb.params.size(); i++) params += (i ? ", " : "") + cb.params[i];
            out.push_back("function " + name + "(" + params + ")");
            if (cb.bodies.size() == 1) {
                for (const std::string& l : cb.bodies[0]) out.push_back(l);
            } else {
                for (const auto& b : cb.bodies) {
                    if (b.empty()) continue;
                    out.push_back("  do");
                    for (const std::string& l : b) out.push_back(l.empty() ? l : "  " + l);
                    out.push_back("  end");
                }
            }
            out.push_back("end");
        }
        if (tweens_) {
            if (!out.empty()) out.emplace_back();
            push("function hxTweenDone_" + uniq_ + "(tag)\n  local key = hx_tweens[tag] and tag or string.gsub(tag, '^tween_', '')\n  local f = hx_tweens[key]\n  if f ~= nil then\n    hx_tweens[key] = nil\n    f()\n  end\nend");
            if (tweenEvents_ && !callbacks_.count("onTweenCompleted")) {
                out.emplace_back();
                push("function onTweenCompleted(tag)\n  hxTweenDone_" + uniq_ + "(tag)\nend");
            }
        }
        auto hook = [&](bool used, const std::string& name, const std::string& list) {
            if (!used) return;
            if (!out.empty()) out.emplace_back();
            push("function " + name + "_" + uniq_ + "(tag)\n  local f = " + list + "[tag] or " + list + "[string.gsub(tag, '^tween_', '')]\n  if f ~= nil then f() end\nend");
        };
        hook(tweenStarts_, "hxTweenStart", "hx_tweenStarts");
        hook(tweenUpdates_, "hxTweenUpdate", "hx_tweenUpdates");
        if (bridge_) {
            if (!out.empty()) out.emplace_back();
            push("function hxCall_" + uniq_ + "(id, ...)\n  local f = hx_calls[id]\n  if f ~= nil then return f(...) end\nend");
        }
        if (sounds_) {
            if (!out.empty()) out.emplace_back();
            push("function onSoundFinished(tag)\n  local f = hx_sounds[tag]\n  if f ~= nil then\n    hx_sounds[tag] = nil\n    f()\n  end\nend");
        }
        if (timers_ && !callbacks_.count("onTimerCompleted")) {
            if (!out.empty()) out.emplace_back();
            push("function onTimerCompleted(tag, loops, loopsLeft)\n  local f = hx_timers[tag]\n  if f ~= nil then\n    if loopsLeft == 0 then hx_timers[tag] = nil end\n    f(tag, loops, loopsLeft)\n  end\nend");
        }
        std::string text;
        for (const std::string& l : out) {
            size_t endPos = l.find_last_not_of(' ');
            text += (endPos == std::string::npos ? "" : l.substr(0, endPos + 1)) + "\n";
        }
        return text;
    }
};

}

HaxeLuaResult convertHaxeToLua(const std::string& source, const HaxeLuaOptions& options) {
    const std::string clean = preprocess(source);
    Translator translator(clean, options);
    try {
        return translator.run();
    } catch (const Unsupported& e) {
        HaxeLuaResult result;
        result.issues.push_back({0, "This script couldn't be converted to Lua: " + e.why + "."});
        return result;
    } catch (const Dropped& e) {
        HaxeLuaResult result;
        result.issues.push_back({0, "This script couldn't be converted to Lua: it depends on " + e.what + "."});
        return result;
    } catch (const std::exception& e) {
        HaxeLuaResult result;
        result.issues.push_back({0, std::string("This script couldn't be converted to Lua: ") + e.what()});
        return result;
    }
}

}
