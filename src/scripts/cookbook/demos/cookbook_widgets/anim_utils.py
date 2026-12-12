# McRogueFace Cookbook - Animation Utilities
"""
Utilities for complex animation orchestration.

Example:
    from cookbook_widgets.anim_utils import AnimationChain, AnimationGroup, delay

    # Sequential animations
    chain = AnimationChain(
        (frame, "x", 200, 0.5),
        delay(0.2),
        (frame, "y", 300, 0.5),
        callback=on_complete
    )
    chain.start()

    # Parallel animations
    group = AnimationGroup(
        (frame, "x", 200, 0.5),
        (frame, "opacity", 0.5, 0.5),
        callback=on_complete
    )
    group.start()
"""
import mcrfpy


class AnimationStep:
    """Base class for animation steps.

    A step is anything with start(callback=None), which calls `callback` (no
    arguments) when it has finished, and stop(), which abandons it without calling it.
    Chains and groups are steps too, so they nest.
    """

    def start(self, callback=None):
        """Start the step, call callback when done."""
        raise NotImplementedError

    def stop(self):
        """Abandon the step: its callback will not be called."""
        raise NotImplementedError


class PropertyAnimation(AnimationStep):
    """Single property animation step.

    Args:
        target: The UI element to animate
        property: Property name (e.g., "x", "y", "opacity")
        value: Target value
        duration: Duration in seconds
        easing: Easing function (default: EASE_OUT)
        start_value: Value the property is set to when the step starts (default: the
            value it has then)
    """

    def __init__(self, target, property_name, value, duration, easing=None, start_value=None):
        self.target = target
        self.property_name = property_name
        self.value = value
        self.duration = duration
        self.easing = easing or mcrfpy.Easing.EASE_OUT
        self.start_value = start_value
        self._animation = None

    def start(self, callback=None):
        """Start the animation; the engine calls back when it completes."""
        if self.start_value is not None:
            setattr(self.target, self.property_name, self.start_value)

        def on_complete(target, property_name, value):
            self._animation = None
            if callback:
                callback()

        self._animation = self.target.animate(self.property_name, self.value, self.duration,
                                              self.easing, callback=on_complete)

    def stop(self):
        """Stop the animation where it is."""
        if self._animation is not None:
            self._animation.stop()
            self._animation = None


class DelayStep(AnimationStep):
    """Delay step - just waits for a duration."""

    def __init__(self, duration):
        self.duration = duration
        self._timer = None

    def start(self, callback=None):
        """Wait for duration then call callback."""
        def on_timer(timer, runtime):
            self._timer = None
            if callback:
                callback()

        self._timer = mcrfpy.Timer(f"delay_step_{id(self)}", on_timer,
                                   max(1, int(self.duration * 1000)), once=True)

    def stop(self):
        """Stop waiting."""
        if self._timer is not None:
            self._timer.stop()
            self._timer = None


class CallbackStep(AnimationStep):
    """Step that calls a function."""

    def __init__(self, func):
        self.func = func

    def start(self, callback=None):
        """Call the function immediately, then callback."""
        self.func()
        if callback:
            callback()

    def stop(self):
        """Nothing to stop: the function has already returned."""


def delay(duration):
    """Create a delay step.

    Args:
        duration: Delay in seconds

    Returns:
        DelayStep object
    """
    return DelayStep(duration)


def callback(func):
    """Create a callback step.

    Args:
        func: Function to call (no arguments)

    Returns:
        CallbackStep object
    """
    return CallbackStep(func)


def _parse_animation_spec(spec):
    """Parse an animation specification.

    Args:
        spec: Either an AnimationStep, or a tuple of (target, property, value, duration[, easing])

    Returns:
        AnimationStep object
    """
    if isinstance(spec, AnimationStep):
        return spec

    if isinstance(spec, tuple):
        if len(spec) == 4:
            target, prop, value, duration = spec
            return PropertyAnimation(target, prop, value, duration)
        elif len(spec) == 5:
            target, prop, value, duration, easing = spec
            return PropertyAnimation(target, prop, value, duration, easing)

    raise ValueError(f"Invalid animation spec: {spec}")


class AnimationChain(AnimationStep):
    """Sequential animation execution.

    Runs animations one after another. Each step must complete before
    the next one starts.

    Args:
        *steps: Animation steps - either AnimationStep objects (chains and groups
                included) or tuples of (target, property, value, duration[, easing])
        callback: Optional function to call when chain completes
        loop: If True, restart chain when it completes

    Example:
        chain = AnimationChain(
            (frame, "x", 200, 0.5),
            delay(0.2),
            (frame, "y", 300, 0.5),
            callback=lambda: print("Done!")
        )
        chain.start()
    """

    def __init__(self, *steps, callback=None, loop=False):
        self.steps = [_parse_animation_spec(s) for s in steps]
        self.callback = callback
        self.loop = loop
        self._current_index = 0
        self._current_step = None
        self._running = False
        self._then = None

    @property
    def running(self):
        """Whether the chain has been started and has not finished or been stopped."""
        return self._running

    def start(self, callback=None):
        """Start the animation chain (from the top, if it is running)."""
        self.stop()
        self._then = callback
        self._current_index = 0
        self._running = True
        self._run_next()

    def stop(self):
        """Stop the animation chain, and the step it is on."""
        self._running = False
        if self._current_step is not None:
            step, self._current_step = self._current_step, None
            step.stop()

    def _run_next(self):
        """Run the next step in the chain."""
        if not self._running:
            return
        self._current_step = None

        if self._current_index >= len(self.steps):
            # Chain complete
            if self.callback:
                self.callback()
            if not self._running:
                return   # stopped by its own callback
            if self.loop and self.steps:
                self._current_index = 0
            else:
                self._running = False
                if self._then:
                    self._then()
                return

        # Run current step
        step = self.steps[self._current_index]
        self._current_index += 1
        self._current_step = step
        step.start(callback=self._run_next)


class AnimationGroup(AnimationStep):
    """Parallel animation execution.

    Runs all animations simultaneously. The group completes when
    all animations have finished.

    Args:
        *steps: Animation steps - either AnimationStep objects (chains and groups
                included) or tuples of (target, property, value, duration[, easing])
        callback: Optional function to call when all animations complete

    Example:
        group = AnimationGroup(
            (frame, "x", 200, 0.5),
            (frame, "opacity", 0.5, 0.3),
            callback=lambda: print("All done!")
        )
        group.start()
    """

    def __init__(self, *steps, callback=None):
        self.steps = [_parse_animation_spec(s) for s in steps]
        self.callback = callback
        self._pending = 0
        self._running = False
        self._then = None

    @property
    def running(self):
        """Whether the group has been started and has not finished or been stopped."""
        return self._running

    def start(self, callback=None):
        """Start all animations in parallel."""
        self.stop()
        self._then = callback
        self._running = True
        self._pending = len(self.steps)
        if not self.steps:
            self._finish()
            return

        for step in self.steps:
            step.start(callback=self._on_step_complete)

    def stop(self):
        """Stop the group, and every step of it that is still running."""
        if self._running:
            self._running = False
            for step in self.steps:
                step.stop()

    def _on_step_complete(self):
        """Called when each step completes."""
        if not self._running:
            return

        self._pending -= 1
        if self._pending <= 0:
            self._finish()

    def _finish(self):
        self._running = False
        if self.callback:
            self.callback()
        if self._then:
            self._then()


class AnimationSequence:
    """Animation sequencing with named steps: each step runs its animations in
    parallel, then goes on to the step it names as next.

    Args:
        start_step: Name of the first step to run
        callback: Optional function to call when sequence ends

    Example:
        seq = AnimationSequence(start_step="open")
        seq.add_step("open", (panel, "h", 200, 0.3), next_step="show")
        seq.add_step("show", (label, "opacity", 1.0, 0.2))
        seq.start()
    """

    def __init__(self, start_step="start", callback=None):
        self.steps = {}
        self.start_step = start_step
        self.callback = callback
        self._current_step = None
        self._group = None
        self._running = False

    @property
    def running(self):
        """Whether the sequence has been started and has not ended or been stopped."""
        return self._running

    @property
    def current_step(self):
        """Name of the step that is running (the last one, once it has ended)."""
        return self._current_step

    def add_step(self, name, *animations, next_step=None):
        """Add a named step.

        Args:
            name: Step name
            *animations: Animation specs for this step
            next_step: Name of next step (or None to end)
        """
        self.steps[name] = {
            "animations": [_parse_animation_spec(a) for a in animations],
            "next": next_step
        }

    def start(self, step_name=None):
        """Start the sequence from a given step (default: start_step)."""
        self.stop()
        name = step_name or self.start_step
        if name not in self.steps:
            raise KeyError(f"AnimationSequence has no step named {name!r}")
        self._running = True
        self._run_step(name)

    def stop(self):
        """Stop the sequence, and the step it is on."""
        self._running = False
        if self._group is not None:
            group, self._group = self._group, None
            group.stop()

    def _run_step(self, name):
        """Run a named step; None ends the sequence."""
        if not self._running:
            return
        self._group = None
        if name is None:
            self._running = False
            if self.callback:
                self.callback()
            return
        if name not in self.steps:
            raise KeyError(f"AnimationSequence has no step named {name!r}")

        self._current_step = name
        step_data = self.steps[name]
        next_step = step_data["next"]

        # Run animations in parallel, then proceed to next step
        self._group = AnimationGroup(
            *step_data["animations"],
            callback=lambda: self._run_step(next_step)
        )
        self._group.start()


# Convenience functions for common patterns. Each returns a step: start() it, or
# put it in a chain or group. Nothing changes on the target until the step starts.

def fade_in(target, duration=0.3, easing=None):
    """Create a fade-in animation (opacity 0 to 1)."""
    return PropertyAnimation(target, "opacity", 1.0, duration, easing, start_value=0.0)


def fade_out(target, duration=0.3, easing=None):
    """Create a fade-out animation (current opacity to 0)."""
    return PropertyAnimation(target, "opacity", 0.0, duration, easing)


def slide_in_from_left(target, distance=100, duration=0.3, easing=None):
    """Create a slide-in from left animation, ending where the target is now."""
    return PropertyAnimation(target, "x", target.x, duration, easing, start_value=target.x - distance)


def slide_in_from_right(target, distance=100, duration=0.3, easing=None):
    """Create a slide-in from right animation, ending where the target is now."""
    return PropertyAnimation(target, "x", target.x, duration, easing, start_value=target.x + distance)


def slide_in_from_top(target, distance=100, duration=0.3, easing=None):
    """Create a slide-in from top animation, ending where the target is now."""
    return PropertyAnimation(target, "y", target.y, duration, easing, start_value=target.y - distance)


def slide_in_from_bottom(target, distance=100, duration=0.3, easing=None):
    """Create a slide-in from bottom animation, ending where the target is now."""
    return PropertyAnimation(target, "y", target.y, duration, easing, start_value=target.y + distance)


def pulse(target, scale_factor=1.1, duration=0.2):
    """Create a pulse animation: a Frame grows around its centre, then shrinks back."""
    x, y, w, h = target.x, target.y, target.w, target.h
    grow_w, grow_h = w * (scale_factor - 1), h * (scale_factor - 1)
    half = duration / 2

    return AnimationChain(
        AnimationGroup(
            (target, "x", x - grow_w / 2, half), (target, "y", y - grow_h / 2, half),
            (target, "w", w + grow_w, half), (target, "h", h + grow_h, half),
        ),
        AnimationGroup(
            (target, "x", x, half), (target, "y", y, half),
            (target, "w", w, half), (target, "h", h, half),
        ),
    )


def shake(target, intensity=5, duration=0.3):
    """Create a shake animation, ending where the target is now."""
    original_x = target.x
    step_duration = duration / 6

    return AnimationChain(
        (target, "x", original_x - intensity, step_duration),
        (target, "x", original_x + intensity, step_duration),
        (target, "x", original_x - intensity * 0.5, step_duration),
        (target, "x", original_x + intensity * 0.5, step_duration),
        (target, "x", original_x - intensity * 0.25, step_duration),
        (target, "x", original_x, step_duration),
    )
