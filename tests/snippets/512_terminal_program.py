# mcrf: objects=[Color,Grid,Key,Scene,TerminalLayer] verified=0.7.0-preview.1 status=ok
# Hosting a program - on_output, write() and the keyboard wiring
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

term = mcrfpy.TerminalLayer(grid_size=(48, 12))
term.background = mcrfpy.Color(16, 16, 24)
grid = mcrfpy.Grid(grid_size=(48, 12), texture=term.texture, pos=(32, 32), layers=[term])
scene.children.append(grid)

# region: program
# A stand-in for a real program: it receives the bytes a PTY would deliver to
# the program's stdin, and answers by writing to the terminal.
class Shell:
    def __init__(self, term):
        self.term = term
        self.line = b""
        term.write("type something, then Enter\r\n> ")

    def feed(self, data):
        for byte in data:
            if byte == 0x0D:                       # Enter arrives as CR
                reply = self.line.decode().upper()
                self.term.write(f"\r\n{reply}\r\n> ")
                self.line = b""
            elif byte == 0x7F:                     # Backspace arrives as DEL
                if self.line:
                    self.line = self.line[:-1]
                    self.term.write("\b \b")
            elif byte >= 0x20:
                self.line += bytes([byte])
                self.term.write(bytes([byte]))     # echo


shell = Shell(term)
# endregion

# region: wiring
# Bytes for the program: encoded keys, typed text, and replies to its queries.
term.on_output = shell.feed
# The keyboard, all of it. The layer sends each keystroke once.
scene.on_key = term.key
scene.on_text = term.text
# endregion

# What a player's keystrokes do, sent by hand so that the scene shows something:
term.text("hello")
term.key(mcrfpy.Key.ENTER)
