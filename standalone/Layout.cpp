#include "core/ChatConfig.h"
#include <iomanip>
#include <locale>
#include <sstream>

namespace standalone {
using javachat::ChatConfig;

// Suppress vanilla top-left HUD chat so native ChatHistory rendering is the sole HUD chat.
// Coordinates, paper doll, and other HUD elements remain untouched.
std::string hud(ChatConfig const& c) {
    if (!c.enabled) return R"({"namespace":"hud"})";
    return R"({
  "namespace": "hud",
  "hud_screen": {
    "$use_loading_bars": false
  },
  "chat_panel/stack_panel": {
    "visible": false
  },
  "chat_grid_item": {
    "visible": false
  },
  "custom_chat_panel": {
    "visible": false
  }
})";
}

// Inherit vanilla chat.text_edit_box so Bedrock's built-in Tab / Shift+Tab autocomplete
// and command intellisense stay intact, while keeping JavaChat's 12px bottom input bar
// and single-Esc close.
std::string chat(ChatConfig const& c) {
    if (!c.enabled) return R"({"namespace":"chat"})";
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(3) << std::boolalpha;
    out << R"({
  "namespace": "chat",
  "chat_screen": {
    "close_on_player_hurt": true,
    "send_telemetry": false,
    "$screen_content": "chat.jc_keyboard_content",
    "$screen_bg_content": "chat.jc_background",
    "$screen_animations": [],
    "$background_animations": [],
    "$use_loading_bars": false,
    "variables": [
      {
        "requires": "$touch",
        "$screen_content": "chat.chat_screen_content",
        "$screen_bg_content": "chat.chat_background"
      }
    ]
  },
  "jc_background": {
    "type": "panel",
    "size": ["100%", "100%"]
  },
  "jc_input_bg": {
    "type": "image",
    "texture": "textures/ui/White",
    "color": [0.0, 0.0, 0.0],
    "size": ["100%", "100%"],
    "alpha": )" << c.backgroundOpacity << R"(
  },
  "jc_text_edit_box@chat.text_edit_box": {
    "anchor_from": "top_left",
    "anchor_to": "top_left",
    "size": ["100%", "100%"],
    "default_focus_precedence": 1,
    "$focus_override_left": "",
    "$text_background_default": "chat.jc_input_bg",
    "$text_background_hover": "chat.jc_input_bg",
    "$text_edit_clipping_panel_size": ["100% + 2px", "100% + 4px"],
    "$text_offset": [-1, 0],
    "$text_edit_box_label_offset": [0, 0],
    "$font_type": "default",
    "$shadow": )" << c.textShadow << R"(,
    "$text_alignment": "left",
    "$place_holder_text": ""
  },
  "jc_keyboard_content": {
    "type": "panel",
    "size": ["100%", "100%"],
    "button_mappings": [
      {
        "from_button_id": "button.menu_exit",
        "to_button_id": "button.chat_menu_cancel",
        "mapping_type": "global"
      },
      {
        "from_button_id": "button.menu_cancel",
        "to_button_id": "button.chat_menu_cancel",
        "mapping_type": "global"
      },
      {
        "from_button_id": "button.menu_autocomplete",
        "to_button_id": "button.chat_autocomplete",
        "mapping_type": "global"
      },
      {
        "from_button_id": "button.menu_autocomplete_back",
        "to_button_id": "button.chat_autocomplete_back",
        "mapping_type": "global"
      }
    ],
    "controls": [
      {
        "chat_bottom_panel": {
          "type": "panel",
          "layer": 2,
          "anchor_from": "bottom_left",
          "anchor_to": "bottom_left",
          "offset": [2, -2],
          "size": ["100% - 4px", 12],
          "min_size": ["100% - 4px", 12],
          "controls": [
            {
              "text_box@chat.jc_text_edit_box": {}
            }
          ]
        }
      },
      {
        "autocomplete_commands_panel@chat.commands_panel": {
          "layer": 4,
          "offset": [2, -16]
        }
      },
      {
        "host_main_panel@host_options.host_panel": {
          "layer": 5
        }
      },
      {
        "popup_factory@chat_settings.popup_factory": {}
      }
    ]
  }
})";
    return out.str();
}
}
