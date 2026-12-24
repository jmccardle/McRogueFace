#!/usr/bin/env python3
"""Animation Chain/Group Demo - Complex animation orchestration

Interactive controls:
    1: Run sequential chain demo
    2: Run parallel group demo
    3: Run callback demo
    4: Run looping demo
    5: Run combined demo
    6: Run helpers demo (shake, pulse, fade, slide)
    R: Reset all animations
    ESC: Exit demo (run by the cookbook launcher, Esc is its own: back to the menu)
"""
import mcrfpy
import sys

# The engine runs chains and groups itself (#797): no Python between the steps.
from mcrfpy import AnimationChain, AnimationGroup, delay

EASE = mcrfpy.Easing.EASE_OUT


# Helpers: each returns a chain or group (a step), to start() or to put in another one.
# Nothing changes on the target until it starts.

def fade_in(target, duration=0.3):
    """Opacity from 0 to 1 (the zero-duration step sets the start value)."""
    return AnimationChain((target, "opacity", 0.0, 0), (target, "opacity", 1.0, duration, EASE))


def fade_out(target, duration=0.3):
    """Opacity from where it is to 0."""
    return AnimationChain((target, "opacity", 0.0, duration, EASE))


def slide_in_from_left(target, distance=100, duration=0.3):
    """Slide in from `distance` px to the left, ending where the target is now."""
    x = target.x
    return AnimationChain((target, "x", x - distance, 0), (target, "x", x, duration, EASE))


def shake(target, intensity=5, duration=0.3):
    """Shake left and right, ending where the target is now."""
    x = target.x
    step = duration / 6
    return AnimationChain(*[(target, "x", x + dx, step, EASE) for dx in
                            (-intensity, intensity, -intensity * 0.5, intensity * 0.5,
                             -intensity * 0.25, 0)])


def pulse(target, scale_factor=1.1, duration=0.2):
    """A Frame grows around its centre, then shrinks back."""
    x, y, w, h = target.x, target.y, target.w, target.h
    grow_w, grow_h = w * (scale_factor - 1), h * (scale_factor - 1)
    half = duration / 2
    return AnimationChain(
        AnimationGroup((target, "x", x - grow_w / 2, half, EASE), (target, "y", y - grow_h / 2, half, EASE),
                       (target, "w", w + grow_w, half, EASE), (target, "h", h + grow_h, half, EASE)),
        AnimationGroup((target, "x", x, half, EASE), (target, "y", y, half, EASE),
                       (target, "w", w, half, EASE), (target, "h", h, half, EASE)),
    )


class AnimationDemo:
    GROUP_START_COLOR = (200, 100, 100)
    GROUP_END_COLOR = (100, 100, 220)

    def __init__(self):
        self.scene = mcrfpy.Scene("animation_demo")
        self.ui = self.scene.children
        self.demo_frames = []
        self.running = {}   # demo name -> its chain or group, while it may be running
        self.callback_count = 0
        self.setup()

    def setup(self):
        """Build the demo scene."""
        # Background
        bg = mcrfpy.Frame(
            pos=(0, 0),
            size=(1024, 768),
            fill_color=mcrfpy.Color(20, 20, 25)
        )
        self.ui.append(bg)

        # Title
        title = mcrfpy.Caption(
            text="Animation Chain/Group Demo",
            pos=(512, 30),
            font_size=28,
            fill_color=mcrfpy.Color(255, 255, 255)
        )
        title.outline = 2
        title.outline_color = mcrfpy.Color(0, 0, 0)
        title.x = 512 - title.w / 2   # a Caption's pos is its top-left corner
        self.ui.append(title)

        # Create demo areas
        self._create_chain_demo()
        self._create_group_demo()
        self._create_callback_demo()
        self._create_loop_demo()
        self._create_combined_demo()
        self._create_helpers_demo()

        # Status display
        self.status = mcrfpy.Caption(
            text="Press 1-6 to run demos, R to reset",
            pos=(50, 676),
            font_size=16,
            fill_color=mcrfpy.Color(100, 200, 100)
        )
        self.ui.append(self.status)

        # Instructions
        instr = mcrfpy.Caption(
            text="1: Chain | 2: Group | 3: Callback | 4: Loop | 5: Combined | 6: Helpers | R: Reset | ESC: Exit",
            pos=(50, 706),
            font_size=14,
            fill_color=mcrfpy.Color(120, 120, 120)
        )
        self.ui.append(instr)

    def _create_chain_demo(self):
        """Create the sequential chain demo area."""
        # Label
        label = mcrfpy.Caption(
            text="1. Sequential Chain",
            pos=(50, 80),
            font_size=16,
            fill_color=mcrfpy.Color(150, 150, 150)
        )
        self.ui.append(label)

        # Description
        desc = mcrfpy.Caption(
            text="Right -> wait -> down -> wait -> left",
            pos=(50, 100),
            font_size=12,
            fill_color=mcrfpy.Color(100, 100, 100)
        )
        self.ui.append(desc)

        # Animated frame
        self.chain_frame = mcrfpy.Frame(
            pos=(50, 130),
            size=(60, 60),
            fill_color=mcrfpy.Color(100, 150, 200),
            outline_color=mcrfpy.Color(150, 200, 255),
            outline=2
        )
        self.demo_frames.append(('chain', self.chain_frame, (50, 130)))
        self.ui.append(self.chain_frame)

    def _create_group_demo(self):
        """Create the parallel group demo area."""
        # Label
        label = mcrfpy.Caption(
            text="2. Parallel Group",
            pos=(350, 80),
            font_size=16,
            fill_color=mcrfpy.Color(150, 150, 150)
        )
        self.ui.append(label)

        # Description
        desc = mcrfpy.Caption(
            text="Move + resize + change color together",
            pos=(350, 100),
            font_size=12,
            fill_color=mcrfpy.Color(100, 100, 100)
        )
        self.ui.append(desc)

        # Animated frame
        self.group_frame = mcrfpy.Frame(
            pos=(350, 130),
            size=(60, 60),
            fill_color=self.GROUP_START_COLOR,
            outline_color=mcrfpy.Color(255, 150, 150),
            outline=2
        )
        self.demo_frames.append(('group', self.group_frame, (350, 130)))
        self.ui.append(self.group_frame)

    def _create_callback_demo(self):
        """Create the callback demo area."""
        # Label
        label = mcrfpy.Caption(
            text="3. Callbacks",
            pos=(650, 80),
            font_size=16,
            fill_color=mcrfpy.Color(150, 150, 150)
        )
        self.ui.append(label)

        # Description
        desc = mcrfpy.Caption(
            text="Each step triggers a callback",
            pos=(650, 100),
            font_size=12,
            fill_color=mcrfpy.Color(100, 100, 100)
        )
        self.ui.append(desc)

        # Animated frame
        self.callback_frame = mcrfpy.Frame(
            pos=(650, 130),
            size=(60, 60),
            fill_color=mcrfpy.Color(100, 200, 100),
            outline_color=mcrfpy.Color(150, 255, 150),
            outline=2
        )
        self.demo_frames.append(('callback', self.callback_frame, (650, 130)))
        self.ui.append(self.callback_frame)

        # Callback counter display
        self.callback_counter = mcrfpy.Caption(
            text="Callbacks: 0",
            pos=(720, 160),
            font_size=12,
            fill_color=mcrfpy.Color(100, 200, 100)
        )
        self.ui.append(self.callback_counter)

    def _create_loop_demo(self):
        """Create the looping demo area."""
        # Label
        label = mcrfpy.Caption(
            text="4. Looping",
            pos=(50, 280),
            font_size=16,
            fill_color=mcrfpy.Color(150, 150, 150)
        )
        self.ui.append(label)

        # Description
        desc = mcrfpy.Caption(
            text="Continuous back-and-forth animation",
            pos=(50, 300),
            font_size=12,
            fill_color=mcrfpy.Color(100, 100, 100)
        )
        self.ui.append(desc)

        # Animated frame
        self.loop_frame = mcrfpy.Frame(
            pos=(50, 330),
            size=(40, 40),
            fill_color=mcrfpy.Color(200, 200, 100),
            outline_color=mcrfpy.Color(255, 255, 150),
            outline=2
        )
        self.demo_frames.append(('loop', self.loop_frame, (50, 330)))
        self.ui.append(self.loop_frame)

    def _create_combined_demo(self):
        """Create the combined demo area."""
        # Label
        label = mcrfpy.Caption(
            text="5. Combined (Chain of Groups)",
            pos=(350, 280),
            font_size=16,
            fill_color=mcrfpy.Color(150, 150, 150)
        )
        self.ui.append(label)

        # Description
        desc = mcrfpy.Caption(
            text="Multiple frames animating in complex patterns",
            pos=(350, 300),
            font_size=12,
            fill_color=mcrfpy.Color(100, 100, 100)
        )
        self.ui.append(desc)

        # Multiple animated frames
        self.combined_frames = []
        colors = [
            mcrfpy.Color(200, 100, 150),
            mcrfpy.Color(150, 100, 200),
            mcrfpy.Color(100, 150, 200),
        ]
        for i, color in enumerate(colors):
            frame = mcrfpy.Frame(
                pos=(350 + i * 70, 330),
                size=(50, 50),
                fill_color=color,
                outline=1
            )
            self.combined_frames.append(frame)
            self.demo_frames.append(('combined', frame, (350 + i * 70, 330)))
            self.ui.append(frame)

    def _create_helpers_demo(self):
        """Create the helper functions demo area."""
        label = mcrfpy.Caption(
            text="6. Helpers",
            pos=(700, 280),
            font_size=16,
            fill_color=mcrfpy.Color(150, 150, 150)
        )
        self.ui.append(label)

        desc = mcrfpy.Caption(
            text="shake, pulse, fade_out, fade_in + slide_in",
            pos=(700, 300),
            font_size=12,
            fill_color=mcrfpy.Color(100, 100, 100)
        )
        self.ui.append(desc)

        self.helpers_frame = mcrfpy.Frame(
            pos=(760, 340),
            size=(60, 60),
            fill_color=mcrfpy.Color(100, 200, 200),
            outline_color=mcrfpy.Color(150, 255, 255),
            outline=2
        )
        self.demo_frames.append(('helpers', self.helpers_frame, (760, 340)))
        self.ui.append(self.helpers_frame)

    def _start(self, name, animation):
        """Start a demo's animation, in place of the one it may still be running."""
        if name in self.running:
            self.running[name].stop()
        self._reset_frames(name)
        self.running[name] = animation
        animation.start()

    def _done(self, text):
        """A completion callback that reports in the status line."""
        return lambda: setattr(self.status, 'text', text)

    def run_chain_demo(self):
        """Run the sequential chain demo."""
        self.status.text = "Running: Sequential Chain"

        chain = AnimationChain(
            (self.chain_frame, "x", 200, 0.5, EASE),
            delay(0.3),
            (self.chain_frame, "y", 200, 0.5, EASE),
            delay(0.3),
            (self.chain_frame, "x", 50, 0.5, EASE),
            callback=self._done('Chain complete!')
        )
        self._start('chain', chain)

    def run_group_demo(self):
        """Run the parallel group demo."""
        self.status.text = "Running: Parallel Group"

        group = AnimationGroup(
            (self.group_frame, "x", 500, 1.0, EASE),
            (self.group_frame, "w", 100, 1.0, EASE),
            (self.group_frame, "h", 100, 1.0, EASE),
            (self.group_frame, "fill_color", self.GROUP_END_COLOR, 1.0, EASE),
            callback=self._done('Group complete!')
        )
        self._start('group', group)

    def run_callback_demo(self):
        """Run the callback demo."""
        self.status.text = "Running: Callbacks"
        self.callback_count = 0
        self.callback_counter.text = "Callbacks: 0"

        def increment_counter():
            self.callback_count += 1
            self.callback_counter.text = f"Callbacks: {self.callback_count}"

        chain = AnimationChain(
            increment_counter,
            (self.callback_frame, "x", 750, 0.3, EASE),
            increment_counter,
            delay(0.2),
            increment_counter,
            (self.callback_frame, "y", 200, 0.3, EASE),
            increment_counter,
            (self.callback_frame, "x", 650, 0.3, EASE),
            increment_counter,
            callback=lambda: setattr(self.status, 'text', f'Callback demo complete! ({self.callback_count} callbacks)')
        )
        self._start('callback', chain)

    def run_loop_demo(self):
        """Run the looping demo."""
        self.status.text = "Running: Looping (press R to stop)"

        loop_chain = AnimationChain(
            (self.loop_frame, "x", 250, 1.0, EASE),
            (self.loop_frame, "x", 50, 1.0, EASE),
            loop=True
        )
        self._start('loop', loop_chain)

    def run_combined_demo(self):
        """Run the combined demo with chain of groups."""
        self.status.text = "Running: Combined"

        # A chain whose steps are groups: each group moves several frames at once,
        # and the next group starts when all of them have arrived.
        frame1, frame2, frame3 = self.combined_frames

        chain = AnimationChain(
            # Phase 1: All move down together
            AnimationGroup(
                (frame1, "y", 450, 0.5, EASE),
                (frame2, "y", 450, 0.5, EASE),
                (frame3, "y", 450, 0.5, EASE),
            ),
            delay(0.3),
            # Phase 2: Spread out horizontally
            AnimationGroup(
                (frame1, "x", 320, 0.3, EASE),
                (frame3, "x", 520, 0.3, EASE),
            ),
            delay(0.3),
            # Phase 3: All return home, sideways then up
            AnimationGroup(
                (frame1, "x", 350, 0.3, EASE),
                (frame3, "x", 490, 0.3, EASE),
            ),
            AnimationGroup(
                (frame1, "y", 330, 0.3, EASE),
                (frame2, "y", 330, 0.3, EASE),
                (frame3, "y", 330, 0.3, EASE),
            ),
            callback=self._done('Combined demo complete!')
        )
        self._start('combined', chain)

    def run_helpers_demo(self):
        """Run the helper functions demo."""
        self.status.text = "Running: Helpers"
        frame = self.helpers_frame

        chain = AnimationChain(
            shake(frame, intensity=12, duration=0.4),
            delay(0.2),
            pulse(frame, scale_factor=1.5, duration=0.4),
            delay(0.2),
            fade_out(frame, 0.4),
            # Together: fade back in while sliding in from the left
            AnimationGroup(
                fade_in(frame, 0.5),
                slide_in_from_left(frame, distance=60, duration=0.5),
            ),
            callback=self._done('Helpers demo complete!')
        )
        self._start('helpers', chain)

    def _reset_frames(self, only=None):
        """Put the frames (of one demo, or of all) back as they were at the start."""
        for name, frame, (orig_x, orig_y) in self.demo_frames:
            if only is not None and name != only:
                continue
            frame.x = orig_x
            frame.y = orig_y
            frame.opacity = 1.0
            if name in ('group', 'helpers'):
                frame.w = 60
                frame.h = 60
            if name == 'group':
                frame.fill_color = self.GROUP_START_COLOR

    def reset_all(self):
        """Reset all animations to initial state."""
        # Stop the animations that are running, then put everything back
        for animation in self.running.values():
            animation.stop()
        self.running.clear()
        self._reset_frames()

        # Reset callback counter
        self.callback_count = 0
        self.callback_counter.text = "Callbacks: 0"

        self.status.text = "All animations reset"

    def on_key(self, key, state):
        """Handle keyboard input."""
        if state != mcrfpy.InputState.PRESSED:
            return

        if key == mcrfpy.Key.ESCAPE:
            sys.exit(0)
        elif key == mcrfpy.Key.NUM_1:
            self.run_chain_demo()
        elif key == mcrfpy.Key.NUM_2:
            self.run_group_demo()
        elif key == mcrfpy.Key.NUM_3:
            self.run_callback_demo()
        elif key == mcrfpy.Key.NUM_4:
            self.run_loop_demo()
        elif key == mcrfpy.Key.NUM_5:
            self.run_combined_demo()
        elif key == mcrfpy.Key.NUM_6:
            self.run_helpers_demo()
        elif key == mcrfpy.Key.R:
            self.reset_all()

    def activate(self):
        """Activate the demo scene."""
        self.scene.on_key = self.on_key
        mcrfpy.current_scene = self.scene


demo = None


def main():
    """Run the animation demo."""
    global demo
    demo = AnimationDemo()
    demo.activate()


if __name__ == "__main__":
    main()
