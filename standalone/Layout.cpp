#include "core/ChatConfig.h"
#include <algorithm>
#include <iomanip>
#include <locale>
#include <sstream>

namespace standalone {
using javachat::ChatConfig;

// Leave the original stack (coordinates, paper doll and game tips) in place.
// Reuse Bedrock's own message factory, visibility rules and content filtering.
std::string hud(ChatConfig const& c) {
    if (!c.enabled) return R"({"namespace":"hud"})";
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(3) << std::boolalpha;
    out << R"({
 "namespace":"hud",
 "root_panel/chat_stack/chat_panel":{"ignored":true},
 "root_panel":{"modifications":[{"array_name":"controls","operation":"insert_back","value":[
  {"javachat_messages@hud.chat_panel":{
    "anchor_from":"bottom_left","anchor_to":"bottom_left",
    "size":[)" << c.width << "," << c.closedHeight << R"(],
    "max_size":["95%","50%"],"clips_children":true,
    "offset":[)" << c.leftOffset << "," << -c.bottomOffset << R"(],
    "bindings":[{"binding_name":"#editor_chat_visible","binding_name_override":"#visible","binding_condition":"always"}]
  }}
 ]}]},
 "chat_grid_item/chat_background":{"alpha":)" << c.backgroundOpacity << R"(},
 "chat_grid_item/chat_background/chat_text":{
    "font_scale_factor":)" << c.fontScale << R"(,"shadow":)" << c.textShadow
        << R"(,"line_padding":)" << c.lineSpacing << R"(},
 "anim_chat_txt_wait":{"duration":)" << c.fadeDelaySec << R"(},
 "anim_chat_bg_wait":{"duration":)" << c.fadeDelaySec << R"(},
 "anim_chat_txt_alpha":{"duration":)" << std::max(0.01f,c.fadeDurationSec) << R"(},
 "anim_chat_bg_alpha":{"from":)" << c.backgroundOpacity
        << R"(,"duration":)" << std::max(0.01f,c.fadeDurationSec) << R"(}
})";
    return out.str();
}

std::string chat(ChatConfig const& c) {
    if (!c.enabled) return R"({"namespace":"chat"})";
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(3) << std::boolalpha;
    out << R"({
 "namespace":"chat",
 "chat_screen":{"$screen_animations":[],"$background_animations":[],"$use_loading_bars":false},
 "chat_background":{"alpha":0},
 "chat_screen_content/messages_panel":{"size":[)" << c.width << "," << c.openHeight << R"(],
   "max_size":["95%","100% - 50px"],"offset":[)" << c.leftOffset << R"(,-27]},
 "messages_text/text":{"shadow":)" << c.textShadow << R"(,"font_scale_factor":)" << c.fontScale
        << R"(,"line_padding":)" << c.lineSpacing << R"(},
 "messages_text":{"modifications":[{"array_name":"controls","operation":"insert_front","value":[
    {"javachat_back":{"type":"image","texture":"textures/ui/Black","layer":-1,
     "size":["100%","100%"],"alpha":)" << c.backgroundOpacity << R"(}}
 ]}]}
})";
    return out.str();
}
}
