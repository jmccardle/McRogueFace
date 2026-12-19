"""McRogueFace - Message Log Widget (enhanced)

Documentation: https://mcrogueface.github.io/cookbook/ui_message_log
Repository: https://github.com/jmccardle/McRogueFace/blob/master/docs/cookbook/ui/ui_message_log_enhanced.py

This code is extracted from the McRogueFace documentation and can be
run directly with: ./mcrogueface path/to/this/file.py
"""

def handle_keys(key, state):
    if state != "start":
        return

    if key == "PageUp":
        log.scroll_up(5)
    elif key == "PageDown":
        log.scroll_down(5)

mcrfpy.keypressScene(handle_keys)

# Or with the mouse wheel on the frame: delta is in notches, +y up (#730)
def on_log_scroll(pos, delta):
    if delta.y > 0:
        log.scroll_up(1)
    elif delta.y < 0:
        log.scroll_down(1)
    return True   # handled: the wheel goes no further

log.frame.on_scroll = on_log_scroll
