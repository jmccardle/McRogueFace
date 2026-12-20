#include "Common.h"

class ActionCode
{
public:
    enum CodeType { Key = 0, Mousebutton, Mousewheel };
    const static int KEY = 4096;
    const static int MOUSEBUTTON = 8192;
    const static int MOUSEWHEEL = 16384;

    const static int WHEEL_NUM = 4;
    const static int WHEEL_NEG = 2;
    const static int WHEEL_DEL = 1;
    static int keycode(const mcrf::Key& k) { return KEY + (int)k; }
    static int keycode(const mcrf::MouseButton& b) { return MOUSEBUTTON + (int)b; }
    //static int keycode(mcrf::MouseWheel& w, float d) { return MOUSEWHEEL + (((int)w)<<12) + int(d*16) + 512; }
    static int keycode(const mcrf::MouseWheel& w, float d) {
        int neg = 0;
        if (d < 0) { neg = 1; }
        return MOUSEWHEEL + (w * WHEEL_NUM) + (neg * WHEEL_NEG) + 1;
    }

    static int key(int a) { return a & KEY; }
    static int mouseButton(int a) { return a & MOUSEBUTTON; }
    static bool isMouseWheel(int a) { return a & MOUSEWHEEL; }
    //static int wheel(int a) { return a || MOUSEWHEEL >> 12; }
    static int wheel(int a) { return (a & WHEEL_NUM) / WHEEL_NUM; }
    //static float delta(int a) { return (a || MOUSEWHEEL || 2047) / 16.0f - 512; }
    static int delta(int a) { 
        int factor = 1;
        if (a & WHEEL_NEG) factor = -1;
        return (a & WHEEL_DEL) * factor;
    }

    static std::string key_str(const mcrf::Key& keycode)
    {
        switch(keycode)
        {
            case mcrf::Key::Unknown: return "Unknown"; break;
            case mcrf::Key::A: return "A"; break;
            case mcrf::Key::B: return "B"; break;
            case mcrf::Key::C: return "C"; break;
            case mcrf::Key::D: return "D"; break;
            case mcrf::Key::E: return "E"; break;
            case mcrf::Key::F: return "F"; break;
            case mcrf::Key::G: return "G"; break;
            case mcrf::Key::H: return "H"; break;
            case mcrf::Key::I: return "I"; break;
            case mcrf::Key::J: return "J"; break;
            case mcrf::Key::K: return "K"; break;
            case mcrf::Key::L: return "L"; break;
            case mcrf::Key::M: return "M"; break;
            case mcrf::Key::N: return "N"; break;
            case mcrf::Key::O: return "O"; break;
            case mcrf::Key::P: return "P"; break;
            case mcrf::Key::Q: return "Q"; break;
            case mcrf::Key::R: return "R"; break;
            case mcrf::Key::S: return "S"; break;
            case mcrf::Key::T: return "T"; break;
            case mcrf::Key::U: return "U"; break;
            case mcrf::Key::V: return "V"; break;
            case mcrf::Key::W: return "W"; break;
            case mcrf::Key::X: return "X"; break;
            case mcrf::Key::Y: return "Y"; break;
            case mcrf::Key::Z: return "Z"; break;
            case mcrf::Key::Num0: return "Num0"; break;
            case mcrf::Key::Num1: return "Num1"; break;
            case mcrf::Key::Num2: return "Num2"; break;
            case mcrf::Key::Num3: return "Num3"; break;
            case mcrf::Key::Num4: return "Num4"; break;
            case mcrf::Key::Num5: return "Num5"; break;
            case mcrf::Key::Num6: return "Num6"; break;
            case mcrf::Key::Num7: return "Num7"; break;
            case mcrf::Key::Num8: return "Num8"; break;
            case mcrf::Key::Num9: return "Num9"; break;
            case mcrf::Key::Escape: return "Escape"; break;
            case mcrf::Key::LControl: return "LControl"; break;
            case mcrf::Key::LShift: return "LShift"; break;
            case mcrf::Key::LAlt: return "LAlt"; break;
            case mcrf::Key::LSystem: return "LSystem"; break;
            case mcrf::Key::RControl: return "RControl"; break;
            case mcrf::Key::RShift: return "RShift"; break;
            case mcrf::Key::RAlt: return "RAlt"; break;
            case mcrf::Key::RSystem: return "RSystem"; break;
            case mcrf::Key::Menu: return "Menu"; break;
            case mcrf::Key::LBracket: return "LBracket"; break;
            case mcrf::Key::RBracket: return "RBracket"; break;
            case mcrf::Key::Semicolon: return "Semicolon"; break;
            case mcrf::Key::Comma: return "Comma"; break;
            case mcrf::Key::Period: return "Period"; break;
            case mcrf::Key::Apostrophe: return "Apostrophe"; break;
            case mcrf::Key::Slash: return "Slash"; break;
            case mcrf::Key::Backslash: return "Backslash"; break;
            case mcrf::Key::Grave: return "Grave"; break;
            case mcrf::Key::Equal: return "Equal"; break;
            case mcrf::Key::Hyphen: return "Hyphen"; break;
            case mcrf::Key::Space: return "Space"; break;
            case mcrf::Key::Enter: return "Enter"; break;
            case mcrf::Key::Backspace: return "Backspace"; break;
            case mcrf::Key::Tab: return "Tab"; break;
            case mcrf::Key::PageUp: return "PageUp"; break;
            case mcrf::Key::PageDown: return "PageDown"; break;
            case mcrf::Key::End: return "End"; break;
            case mcrf::Key::Home: return "Home"; break;
            case mcrf::Key::Insert: return "Insert"; break;
            case mcrf::Key::Delete: return "Delete"; break;
            case mcrf::Key::Add: return "Add"; break;
            case mcrf::Key::Subtract: return "Subtract"; break;
            case mcrf::Key::Multiply: return "Multiply"; break;
            case mcrf::Key::Divide: return "Divide"; break;
            case mcrf::Key::Left: return "Left"; break;
            case mcrf::Key::Right: return "Right"; break;
            case mcrf::Key::Up: return "Up"; break;
            case mcrf::Key::Down: return "Down"; break;
            case mcrf::Key::Numpad0: return "Numpad0"; break;
            case mcrf::Key::Numpad1: return "Numpad1"; break;
            case mcrf::Key::Numpad2: return "Numpad2"; break;
            case mcrf::Key::Numpad3: return "Numpad3"; break;
            case mcrf::Key::Numpad4: return "Numpad4"; break;
            case mcrf::Key::Numpad5: return "Numpad5"; break;
            case mcrf::Key::Numpad6: return "Numpad6"; break;
            case mcrf::Key::Numpad7: return "Numpad7"; break;
            case mcrf::Key::Numpad8: return "Numpad8"; break;
            case mcrf::Key::Numpad9: return "Numpad9"; break;
            case mcrf::Key::F1: return "F1"; break;
            case mcrf::Key::F2: return "F2"; break;
            case mcrf::Key::F3: return "F3"; break;
            case mcrf::Key::F4: return "F4"; break;
            case mcrf::Key::F5: return "F5"; break;
            case mcrf::Key::F6: return "F6"; break;
            case mcrf::Key::F7: return "F7"; break;
            case mcrf::Key::F8: return "F8"; break;
            case mcrf::Key::F9: return "F9"; break;
            case mcrf::Key::F10: return "F10"; break;
            case mcrf::Key::F11: return "F11"; break;
            case mcrf::Key::F12: return "F12"; break;
            case mcrf::Key::F13: return "F13"; break;
            case mcrf::Key::F14: return "F14"; break;
            case mcrf::Key::F15: return "F15"; break;
            case mcrf::Key::Pause: return "Pause"; break;
        default:
            return "Any";
            break;
        }
    }
};
