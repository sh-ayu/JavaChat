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
 "chat_screen":{
    "$screen_content":"chat.jc_keyboard_content",
    "$screen_animations":[],"$background_animations":[],"$use_loading_bars":false,
    "variables":[{"requires":"$touch","$screen_content":"chat.chat_screen_content"}]
 },
 "chat_background":{"alpha":0},
 "jc_input_bg":{
   "type":"image","texture":"textures/ui/White","color":[0,0,0],
   "size":["100%","100%"],"alpha":)" << c.backgroundOpacity << R"(
 },
 "jc_keyboard_content":{
   "type":"panel","size":["100%","100%"],
   "controls":[
     {"messages_panel@chat.messages_scrolling_panel":{
       "size":[)" << c.width << "," << c.openHeight << R"(],
       "max_size":["95%","100% - 24px"],"offset":[)" << c.leftOffset << R"(,-18]
     }},
     {"chat_bottom_panel":{
       "type":"panel","layer":2,"anchor_from":"bottom_left","anchor_to":"bottom_left",
       "offset":[2,-2],"size":["100% - 4px",12],"min_size":["100% - 4px",12],
       "controls":[
         {"text_box@chat.text_edit_box":{
           "size":["100%","100%"],"$focus_override_left":"",
           "$text_background_default":"chat.jc_input_bg","$text_background_hover":"chat.jc_input_bg",
           "$text_edit_clipping_panel_size":["100% + 2px","100% + 4px"],
           "$text_offset":[-1,0],"$text_edit_box_label_offset":[0,0],
           "$shadow":true,"$text_alignment":"left","$place_holder_text":""
         }}
       ]
     }},
     {"new_messages_button@chat.new_messages_button":{"layer":3}},
     {"autocomplete_commands_panel@chat.commands_panel":{"layer":4,"offset":[2,-16]}},
     {"host_main_panel@host_options.host_panel":{"layer":5}},
     {"popup_factory@chat_settings.popup_factory":{}}
   ]
 },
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
