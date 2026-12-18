#include "Config.h"

#include <algorithm>
#include <cstdio>
#include <memory>

#include "esp_log.h"

// Embedded by EMBED_TXTFILES in main/CMakeLists.txt.
extern const char def_cfg_start[] asm("_binary_default_config_json_start");
extern const char def_cfg_end[] asm("_binary_default_config_json_end");

namespace cfg {
namespace {

constexpr char TAG[] = "cfg";

using JsonPtr = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;

std::string fieldText(const cJSON* parent, const char* key) {
    if (!parent) return {};
    return scalarText(cJSON_GetObjectItem(parent, key));
}

// `on` may be a scalar or an array of them.
void collectOnValues(const cJSON* item, std::vector<std::string>& out) {
    if (!item) return;
    if (cJSON_IsArray(item)) {
        const cJSON* v = nullptr;
        cJSON_ArrayForEach(v, item) out.push_back(scalarText(v));
    } else {
        out.push_back(scalarText(item));
    }
    std::erase_if(out, [](const std::string& s) { return s.empty(); });
}

bool parseClockTime(const std::string& s, int& minutes) {
    int h = 0, m = 0;
    char extra = 0;
    if (sscanf(s.c_str(), "%d:%d%c", &h, &m, &extra) != 2) return false;
    if (h < 0 || h > 23 || m < 0 || m > 59) return false;
    minutes = h * 60 + m;
    return true;
}

bool parseButton(const cJSON* item, int row, UiConfig& out, std::string& err) {
    Button b;
    b.row = row;
    b.label = fieldText(item, "label");
    b.showState = fieldText(item, "show") == "state";

    const cJSON* publish = cJSON_GetObjectItem(item, "publish");
    b.topic = fieldText(publish, "topic");
    b.on    = fieldText(publish, "on");
    b.off   = fieldText(publish, "off");
    b.press = fieldText(publish, "press");

    const cJSON* state = cJSON_GetObjectItem(item, "state");
    if (cJSON_IsObject(state)) {
        b.stateTopic = fieldText(state, "topic");
        b.statePath  = fieldText(state, "path");
        collectOnValues(cJSON_GetObjectItem(state, "on"), b.onValues);
        if (!b.stateTopic.empty() && b.onValues.empty()) b.onValues.emplace_back("ON");
    }

    const cJSON* query = cJSON_GetObjectItem(item, "query");
    if (cJSON_IsObject(query)) {
        b.queryTopic   = fieldText(query, "topic");
        b.queryPayload = fieldText(query, "payload");
    }

    if (b.label.empty()) {
        err = "button without a label";
        return false;
    }
    if (b.topic.empty()) {
        err = "'" + b.label + "' has no publish.topic";
        return false;
    }
    if (b.press.empty() && (b.on.empty() || b.off.empty())) {
        err = "'" + b.label + "' needs publish.on + publish.off (toggle) or publish.press (momentary)";
        return false;
    }
    out.buttons.push_back(std::move(b));
    return true;
}

}  // namespace

std::string scalarText(const cJSON* item) {
    if (!item) return {};
    if (cJSON_IsString(item)) return item->valuestring ? item->valuestring : "";
    if (cJSON_IsBool(item)) return cJSON_IsTrue(item) ? "true" : "false";
    if (cJSON_IsNumber(item)) {
        char buf[32];
        snprintf(buf, sizeof buf, "%g", item->valuedouble);  // 1, not 1.000000
        return buf;
    }
    return {};
}

bool parse(const std::string& json, UiConfig& out, std::string& err) {
    out = UiConfig{};
    err.clear();

    if (json.empty()) {
        err = "empty config";
        return false;
    }

    const JsonPtr root(cJSON_Parse(json.c_str()), cJSON_Delete);
    if (!root) {
        const char* at = cJSON_GetErrorPtr();
        err = std::string("invalid JSON near: ") + (at ? at : "?");
        return false;
    }

    const cJSON* rows = cJSON_GetObjectItem(root.get(), "rows");
    if (!cJSON_IsArray(rows)) {
        err = "missing 'rows' array";
        return false;
    }

    bool ok = true;
    int rowIdx = 0;
    const cJSON* row = nullptr;
    cJSON_ArrayForEach(row, rows) {
        if (rowIdx >= static_cast<int>(kMaxRows)) {
            err = "too many rows";
            ok = false;
            break;
        }
        const cJSON* height = cJSON_GetObjectItem(row, "height");
        out.rowHeights.push_back(cJSON_IsNumber(height)
                                     ? static_cast<int>(height->valuedouble)
                                     : 0);

        const cJSON* buttons = cJSON_GetObjectItem(row, "buttons");
        if (!cJSON_IsArray(buttons)) {
            err = "row " + std::to_string(rowIdx) + " has no 'buttons' array";
            ok = false;
            break;
        }
        const cJSON* button = nullptr;
        cJSON_ArrayForEach(button, buttons) {
            if (out.buttons.size() >= kMaxButtons) {
                err = "too many buttons";
                ok = false;
                break;
            }
            if (!parseButton(button, rowIdx, out, err)) {
                ok = false;
                break;
            }
        }
        if (!ok) break;
        rowIdx++;
    }

    if (ok) {
        const cJSON* title = cJSON_GetObjectItem(root.get(), "title");
        if (cJSON_IsString(title)) out.title = title->valuestring;

        const cJSON* poll = cJSON_GetObjectItem(root.get(), "poll_s");
        if (cJSON_IsNumber(poll)) {
            const int secs = static_cast<int>(poll->valuedouble);
            out.pollSeconds = secs > 0 ? secs : 0;  // 0 disables periodic queries
        }
        const cJSON* keep = cJSON_GetObjectItem(root.get(), "keep_bright");
        if (cJSON_IsArray(keep)) {
            const cJSON* item = nullptr;
            cJSON_ArrayForEach(item, keep) {
                const std::string label = scalarText(item);
                const bool known = std::any_of(out.buttons.begin(), out.buttons.end(),
                                               [&](const Button& b) { return b.label == label; });
                if (label.empty() || !known) {
                    err = "'keep_bright' names unknown button '" + label + "'";
                    ok = false;
                    break;
                }
                out.keepBright.push_back(label);
            }
        } else if (keep) {
            err = "'keep_bright' must be an array of button labels";
            ok = false;
        }
        const cJSON* nc = cJSON_GetObjectItem(root.get(), "night_clock");
        if (nc) {
            if (!cJSON_IsObject(nc)) {
                err = "'night_clock' must be an object";
                ok = false;
            } else {
                out.nightClock.enabled = cJSON_IsTrue(cJSON_GetObjectItem(nc, "enabled"));
                const std::string start = fieldText(nc, "start");
                const std::string end = fieldText(nc, "end");
                if (start.empty() != end.empty()) {
                    err = "'night_clock' needs both start and end";
                    ok = false;
                } else if (!start.empty()) {
                    if (!parseClockTime(start, out.nightClock.startMin) ||
                        !parseClockTime(end, out.nightClock.endMin)) {
                        err = "'night_clock' times must be HH:MM";
                        ok = false;
                    } else if (out.nightClock.startMin == out.nightClock.endMin) {
                        err = "'night_clock' start and end must differ";
                        ok = false;
                    }
                }
                if (out.nightClock.enabled &&
                    (out.nightClock.startMin < 0 || out.nightClock.endMin < 0)) {
                    err = "'night_clock.enabled' needs start and end";
                    ok = false;
                }
                const cJSON* b = cJSON_GetObjectItem(nc, "brightness");
                if (cJSON_IsNumber(b)) {
                    out.nightClock.brightness =
                        std::clamp(static_cast<int>(b->valuedouble), 1, 20);
                }
                const cJSON* wt = cJSON_GetObjectItem(nc, "wake_timeout_s");
                if (cJSON_IsNumber(wt)) {
                    out.nightClock.wakeTimeoutSec =
                        std::clamp(static_cast<int>(wt->valuedouble), 3, 120);
                }
                const cJSON* ig = cJSON_GetObjectItem(nc, "idle_grace_s");
                if (cJSON_IsNumber(ig)) {
                    out.nightClock.idleGraceSec =
                        std::clamp(static_cast<int>(ig->valuedouble), 0, 3600);
                }
            }
        }
        if (out.buttons.empty()) {
            err = "config has no buttons";
            ok = false;
        }
    }

    if (!ok) out = UiConfig{};
    return ok;
}

const char* defaultJson() {
    static const std::string text = [] {
        size_t len = static_cast<size_t>(def_cfg_end - def_cfg_start);
        // EMBED_TXTFILES appends a NUL, and the file ends in newlines.
        while (len > 0 && (def_cfg_start[len - 1] == '\0' || def_cfg_start[len - 1] == '\n'))
            len--;
        return std::string(def_cfg_start, len);
    }();
    return text.c_str();
}

}  // namespace cfg
