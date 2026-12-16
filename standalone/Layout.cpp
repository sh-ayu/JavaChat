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

// Match JavaChatUI's lightweight bottom 12px input bar with full Tab autocomplete,
// Shift+Tab reverse autocomplete, Up/Down history, single-Esc close, and pixel font.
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
  "jc_text_edit_box@common.text_edit_box": {
    "anchor_from": "top_left",
    "anchor_to": "top_left",
    "size": ["100%", "100%"],
    "max_length": "$max_text_edit_length",
    "always_listening": true,
    "$text_box_name": "#message_text_box",
    "$text_edit_box_content_binding_name": "#message_text_box_content",
    "default_focus_precedence": 1,
    "$focus_id": "text_edit_box_focus_id",
    "$focus_override_left": "",
    "$text_box_tts_header": "accessibility.chat.tts.textboxTitle",
    "$text_background_default": "chat.jc_input_bg",
    "$text_background_hover": "chat.jc_input_bg",
    "$text_edit_clipping_panel_size": ["100% + 2px", "100% + 4px"],
    "$text_offset": [-1, 0],
    "$text_edit_box_label_offset": [0, 0],
    "$font_type": "default",
    "$shadow": )" << c.textShadow << R"(,
    "$text_alignment": "left",
    "$place_holder_text": "",
    "bindings": [
      {
        "binding_type": "$text_edit_box_enabled_binding_type",
        "binding_collection_name": "$text_edit_box_grid_collection_name",
        "binding_name": "$text_box_enabled_binding_name",
        "binding_name_override": "#enabled"
      },
      {
        "binding_name": "#text_edit_box_focus_override_up",
        "binding_name_override": "#focus_change_up"
      },
      {
        "binding_name": "#text_edit_box_focus_override_down",
        "binding_name_override": "#focus_change_down"
      }
    ],
    "button_mappings": [
      {
        "from_button_id": "button.menu_select",
        "to_button_id": "$text_edit_box_selected_to_button_id",
        "handle_select": true,
        "handle_deselect": false,
        "mapping_type": "pressed"
      },
      {
        "from_button_id": "button.menu_select",
        "to_button_id": "$text_edit_box_selected_to_button_id",
        "handle_select": false,
        "handle_deselect": true,
        "mapping_type": "global",
        "consume_event": false
      },
      {
        "from_button_id": "button.menu_ok",
        "to_button_id": "$text_edit_box_selected_to_button_id",
        "handle_select": true,
        "handle_deselect": false,
        "mapping_type": "pressed"
      },
      {
        "from_button_id": "button.menu_ok",
        "to_button_id": "$text_edit_box_selected_to_button_id",
        "handle_select": false,
        "handle_deselect": false,
        "mapping_type": "global"
      },
      {
        "from_button_id": "button.menu_cancel",
        "to_button_id": "$text_edit_box_deselected_to_button_id",
        "handle_select": false,
        "handle_deselect": true,
        "consume_event": false,
        "mapping_type": "global"
      },
      {
        "to_button_id": "$text_edit_box_hovered_button_id",
        "mapping_type": "pressed"
      },
      {
        "from_button_id": "$text_edit_box_clear_from_button_id",
        "to_button_id": "$text_edit_box_clear_to_button_id",
        "handle_select": false,
        "handle_deselect": false,
        "mapping_type": "focused"
      },
      {
        "from_button_id": "button.menu_autocomplete",
        "to_button_id": "button.chat_autocomplete",
        "handle_select": true,
        "handle_deselect": false,
        "mapping_type": "global"
      },
      {
        "from_button_id": "button.menu_autocomplete_back",
        "to_button_id": "button.chat_autocomplete_back",
        "handle_select": true,
        "handle_deselect": false,
        "mapping_type": "global"
      },
      {
        "from_button_id": "button.menu_textedit_up",
        "to_button_id": "button.chat_previous_message",
        "handle_select": true,
        "handle_deselect": false,
        "mapping_type": "focused"
      },
      {
        "from_button_id": "button.menu_textedit_down",
        "to_button_id": "button.chat_next_message",
        "handle_select": true,
        "handle_deselect": false,
        "mapping_type": "focused"
      }
    ]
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
