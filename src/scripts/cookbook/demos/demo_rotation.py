#!/usr/bin/env python3
"""Rotation Demo - Transform rotation and origin points

Interactive controls:
    Left/Right: Rotate selected element
    Up/Down: Adjust auto-rotation speed
    1-4: Select element to rotate
    O: Cycle origin point of element 4
    R: Reset all rotations
    A: Toggle auto-rotation
    ESC: Exit demo (run by the cookbook launcher, Esc is its own: back to the menu)

Rotation properties:
    - rotation: Angle in degrees, clockwise
    - origin: (x, y) point of the element, in its own coordinates, that it turns
      around. It is also the point that `pos` places: an element with origin
      (w/2, h/2) is centered on its pos.
    - A Frame's children live in its own coordinates, so they turn with it.
      To keep something upright while a frame turns, make it a sibling of the
      frame (not a child) and place it with frame.to_global(point).
"""
import mcrfpy
import sys


class RotationDemo:
    STEP = 15  # degrees per Left/Right press

    def __init__(self):
        self.scene = mcrfpy.Scene("rotation_demo")
        self.ui = self.scene.children
        self.elements = []      # (name, drawable)
        self.angle_labels = []  # one Caption per element
        self.selected = 0
        self.auto_rotate = False
        self.rotation_speed = 45  # degrees per second
        self.origin_index = 0
        self.setup()

    def setup(self):
        """Build the demo scene."""
        # Background
        bg = mcrfpy.Frame(
            pos=(0, 0),
            size=(1024, 768),
            fill_color=mcrfpy.Color(15, 15, 20)
        )
        self.ui.append(bg)

        # Title
        title = mcrfpy.Caption(
            text="Rotation Demo",
            pos=(512, 30),
            font_size=28,
            fill_color=mcrfpy.Color(255, 255, 255)
        )
        title.outline = 2
        title.outline_color = mcrfpy.Color(0, 0, 0)
        title.x = 512 - title.w / 2   # a Caption's pos is its top-left corner
        self.ui.append(title)

        # Create rotatable elements
        self._create_frame_demo(100, 120)
        self._create_sprite_demo(400, 120)
        self._create_caption_demo(700, 120)
        self._create_origin_demo(170, 440)

        # Control panel
        self._create_control_panel()

        # Instructions
        instr = mcrfpy.Caption(
            text="Left/Right: Rotate | 1-4: Select | O: Cycle origin | A: Auto-rotate | Up/Down: Speed | R: Reset | ESC: Exit",
            pos=(50, 712),
            font_size=14,
            fill_color=mcrfpy.Color(120, 120, 120)
        )
        self.ui.append(instr)
        # Above everything appended before it (each append goes on top), so the
        # turning frames never cover the upright tag.
        self.upright_tag.z_index = max(c.z_index for c in self.ui) + 10
        self._update_labels()

        # Start update timer for auto-rotation
        self.timer = mcrfpy.Timer("rotation_update", self._update, 16)  # ~60fps
        self._last_runtime = None

    def _centered_caption(self, text, center_x, y, size=16, color=(150, 150, 150)):
        """Add a caption to the scene, centered on center_x."""
        caption = mcrfpy.Caption(text=text, pos=(0, y), font_size=size, fill_color=color)
        caption.x = center_x - caption.w / 2
        self.ui.append(caption)
        caption.z_index = 10000   # above the elements, which sweep over the labels as they turn
        return caption

    def _add_element(self, name, element, center_x, label_y):
        """Register a rotatable element and the caption that shows its angle."""
        self.elements.append((name, element))
        self.angle_labels.append((self._centered_caption("", center_x, label_y, 14), center_x))

    def _create_frame_demo(self, x, y):
        """Create rotating frame demo."""
        self._centered_caption("1. Frame Rotation", x + 100, y - 30)

        # Rotatable frame: origin at its center, so pos is where the center goes.
        # Its children are in its own coordinates and turn with it.
        frame = mcrfpy.Frame(
            pos=(x + 100, y + 100),
            size=(200, 200),
            fill_color=mcrfpy.Color(80, 100, 140),
            outline_color=mcrfpy.Color(120, 150, 200),
            outline=3
        )
        frame.origin = (100, 100)

        # Add child content
        inner = mcrfpy.Frame(
            pos=(50, 50),
            size=(100, 100),
            fill_color=mcrfpy.Color(100, 120, 160),
            outline=1
        )
        frame.children.append(inner)

        content = mcrfpy.Caption(
            text="Rotates!",
            pos=(0, 0),
            font_size=14,
            fill_color=mcrfpy.Color(255, 255, 255)
        )
        content.align = mcrfpy.Alignment.CENTER
        inner.children.append(content)

        self.ui.append(frame)
        self._add_element('Frame', frame, x + 100, y + 250)

        # A sibling, not a child: it stays upright, and follows the middle of the
        # frame's top edge, wherever the turn takes it (see _place_upright_tag).
        tag = mcrfpy.Caption(
            text="upright",
            pos=(0, 0),
            font_size=12,
            fill_color=mcrfpy.Color(255, 220, 100)
        )
        tag.origin = (tag.w / 2, tag.h / 2)
        self.ui.append(tag)
        self.rotating_frame = frame
        self.upright_tag = tag

    def _create_sprite_demo(self, x, y):
        """Create rotating sprite demo."""
        self._centered_caption("2. Sprite Rotation", x + 100, y - 30)

        # A 16x16 sprite drawn 10 times larger. A sprite's origin is in texture
        # pixels: (8, 8) is its center.
        sprite = mcrfpy.Sprite(
            pos=(x + 100, y + 100),
            texture=mcrfpy.default_texture,
            sprite_index=84
        )
        sprite.scale = 10.0
        sprite.origin = (8, 8)

        self.ui.append(sprite)
        self._add_element('Sprite', sprite, x + 100, y + 250)

    def _create_caption_demo(self, x, y):
        """Create rotating caption demo."""
        self._centered_caption("3. Caption Rotation", x + 100, y - 30)

        # Background for visibility
        caption_bg = mcrfpy.Frame(
            pos=(x, y),
            size=(200, 200),
            fill_color=mcrfpy.Color(40, 40, 50),
            outline_color=mcrfpy.Color(80, 80, 100),
            outline=1
        )
        self.ui.append(caption_bg)

        # Rotatable caption, turning around the middle of its text
        caption = mcrfpy.Caption(
            text="Rotating Text!",
            pos=(x + 100, y + 100),
            font_size=22,
            fill_color=mcrfpy.Color(255, 200, 100)
        )
        caption.outline = 2
        caption.outline_color = mcrfpy.Color(0, 0, 0)
        caption.origin = (caption.w / 2, caption.h / 2)

        self.ui.append(caption)
        self._add_element('Caption', caption, x + 100, y + 250)

    def _create_origin_demo(self, x, y):
        """Create demo showing different origin points."""
        self._centered_caption("4. Origin Point Demo (press 4, then O to cycle and Left/Right to turn)",
                               x + 200, y - 30)

        # Where the frame lies when it is not rotated
        self.origin_home = (x, y)
        outline = mcrfpy.Frame(
            pos=(x, y),
            size=(400, 200),
            fill_color=mcrfpy.Color(0, 0, 0, 0),
            outline_color=mcrfpy.Color(70, 70, 90),
            outline=1
        )
        self.ui.append(outline)

        # Large frame to show origin effects
        origin_frame = mcrfpy.Frame(
            pos=(x, y),
            size=(400, 200),
            fill_color=mcrfpy.Color(140, 80, 100, 220),
            outline_color=mcrfpy.Color(200, 120, 150),
            outline=3
        )

        # Origin marker
        origin_marker = mcrfpy.Frame(
            pos=(0, 0),
            size=(12, 12),
            fill_color=mcrfpy.Color(255, 255, 0),
            outline=0
        )
        origin_frame.children.append(origin_marker)
        self.origin_marker = origin_marker

        # Origin name
        origin_label = mcrfpy.Caption(
            text="",
            pos=(0, 0),
            font_size=16,
            fill_color=mcrfpy.Color(255, 255, 255)
        )
        origin_label.align = mcrfpy.Alignment.CENTER
        origin_frame.children.append(origin_label)
        self.origin_name_label = origin_label

        self.ui.append(origin_frame)
        self.origin_frame = origin_frame
        self._add_element('Origin Demo', origin_frame, x + 200, y + 215)

        # Origin positions to cycle through
        self.origins = [
            ("Top-Left", (0, 0)),
            ("Top-Center", (200, 0)),
            ("Top-Right", (400, 0)),
            ("Center-Left", (0, 100)),
            ("Center", (200, 100)),
            ("Center-Right", (400, 100)),
            ("Bottom-Left", (0, 200)),
            ("Bottom-Center", (200, 200)),
            ("Bottom-Right", (400, 200)),
        ]
        self._set_origin(0)

    def _create_control_panel(self):
        """Create control panel showing current state."""
        panel = mcrfpy.Frame(
            pos=(770, 440),
            size=(220, 130),
            fill_color=mcrfpy.Color(30, 30, 40),
            outline_color=mcrfpy.Color(60, 60, 80),
            outline=1
        )
        self.ui.append(panel)

        panel_title = mcrfpy.Caption(
            text="Status",
            pos=(0, 10),
            font_size=16,
            fill_color=mcrfpy.Color(200, 200, 200)
        )
        panel_title.x = (panel.w - panel_title.w) / 2
        panel.children.append(panel_title)

        self.selected_label = mcrfpy.Caption(
            text="Selected: Frame",
            pos=(15, 40),
            font_size=14,
            fill_color=mcrfpy.Color(150, 150, 150)
        )
        panel.children.append(self.selected_label)

        self.speed_label = mcrfpy.Caption(
            text=f"Speed: {self.rotation_speed}\u00b0/sec",
            pos=(15, 65),
            font_size=14,
            fill_color=mcrfpy.Color(150, 150, 150)
        )
        panel.children.append(self.speed_label)

        self.auto_label = mcrfpy.Caption(
            text="Auto-rotate: Off",
            pos=(15, 90),
            font_size=14,
            fill_color=mcrfpy.Color(200, 100, 100)
        )
        panel.children.append(self.auto_label)

    def _update(self, timer, runtime):
        """Timer callback: auto-rotation, by the time since the last call."""
        if self._last_runtime is None:
            self._last_runtime = runtime
        dt = (runtime - self._last_runtime) / 1000.0
        self._last_runtime = runtime

        if self.auto_rotate:
            for name, element in self.elements:
                element.rotation = (element.rotation + self.rotation_speed * dt) % 360
            self._update_labels()

    def _place_upright_tag(self):
        """Put the upright sibling on the middle of the turned frame's top edge."""
        p = self.rotating_frame.to_global((100, -20))
        self.upright_tag.pos = (p.x, p.y)

    def _update_labels(self):
        """Update the angle display labels, and mark the selected element's."""
        self._place_upright_tag()
        for i, ((name, element), (label, center_x)) in enumerate(zip(self.elements, self.angle_labels)):
            label.text = f"{element.rotation:.1f}\u00b0"
            label.x = center_x - label.w / 2
            if i == self.selected:
                label.fill_color = mcrfpy.Color(255, 220, 100)
            else:
                label.fill_color = mcrfpy.Color(150, 150, 150)

    def _set_origin(self, index):
        """Give the origin demo's frame one of the nine origins."""
        self.origin_index = index
        name, (ox, oy) = self.origins[index]

        # pos places the origin point: move pos with it, so that the frame stays
        # where it is and only its pivot changes.
        self.origin_frame.origin = (ox, oy)
        self.origin_frame.x = self.origin_home[0] + ox
        self.origin_frame.y = self.origin_home[1] + oy

        self.origin_name_label.text = f"Origin: {name}"
        self.origin_name_label.realign()
        # Move marker to show origin position (kept inside the frame)
        self.origin_marker.x = min(max(ox - 6, 0), 400 - 12)
        self.origin_marker.y = min(max(oy - 6, 0), 200 - 12)

    def on_key(self, key, state):
        """Handle keyboard input."""
        if state == mcrfpy.InputState.RELEASED:
            return  # PRESSED and REPEATED pass; one-shot keys still need PRESSED (#549)
        if state == mcrfpy.InputState.REPEATED and key not in (
                mcrfpy.Key.LEFT, mcrfpy.Key.RIGHT, mcrfpy.Key.UP, mcrfpy.Key.DOWN):
            return

        select = {mcrfpy.Key.NUM_1: 0, mcrfpy.Key.NUM_2: 1, mcrfpy.Key.NUM_3: 2, mcrfpy.Key.NUM_4: 3}

        if key == mcrfpy.Key.ESCAPE:
            sys.exit(0)
        elif key == mcrfpy.Key.LEFT:
            # Rotate left (counter-clockwise)
            name, element = self.elements[self.selected]
            element.rotation = (element.rotation - self.STEP) % 360
        elif key == mcrfpy.Key.RIGHT:
            # Rotate right (clockwise)
            name, element = self.elements[self.selected]
            element.rotation = (element.rotation + self.STEP) % 360
        elif key == mcrfpy.Key.UP:
            self.rotation_speed = min(180, self.rotation_speed + 15)
            self.speed_label.text = f"Speed: {self.rotation_speed}\u00b0/sec"
        elif key == mcrfpy.Key.DOWN:
            self.rotation_speed = max(15, self.rotation_speed - 15)
            self.speed_label.text = f"Speed: {self.rotation_speed}\u00b0/sec"
        elif key in select:
            self.selected = select[key]
            self.selected_label.text = f"Selected: {self.elements[self.selected][0]}"
        elif key == mcrfpy.Key.O:
            self._set_origin((self.origin_index + 1) % len(self.origins))
        elif key == mcrfpy.Key.A:
            self.auto_rotate = not self.auto_rotate
            if self.auto_rotate:
                self.auto_label.text = "Auto-rotate: On"
                self.auto_label.fill_color = mcrfpy.Color(100, 200, 100)
            else:
                self.auto_label.text = "Auto-rotate: Off"
                self.auto_label.fill_color = mcrfpy.Color(200, 100, 100)
        elif key == mcrfpy.Key.R:
            # Reset all rotations
            for name, element in self.elements:
                element.rotation = 0
            self._set_origin(0)
        self._update_labels()

    def activate(self):
        """Activate the demo scene."""
        self.scene.on_key = self.on_key
        mcrfpy.current_scene = self.scene


demo = None


def main():
    """Run the rotation demo."""
    global demo
    demo = RotationDemo()
    demo.activate()


if __name__ == "__main__":
    main()
