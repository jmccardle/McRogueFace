"""Engine versions: their order, what `engine-version` in mcrf.toml requires, and how an
engine that is not running says which version it is (#718).

A version is ``X.Y.Z``, or ``X.Y.Z-`` and ``dev``, ``preview.N`` or ``rc.N``, in the order

    0.7.0-dev < 0.7.0-preview.1 < 0.7.0-preview.3 < 0.7.0-rc.1 < 0.7.0 < 0.7.1-dev

``-dev`` is what master says from the start of a cycle to its end, between previews too, so a
0.7.0-dev build may be older or newer than 0.7.0-preview.3 and its version cannot say. It
counts as older than every other 0.7.0 version except in one case: against a requirement for a
0.7.0 pre-release it is accepted with a warning, because refusing would lock out developers on
master and accepting in silence would hide a build that may be too old. It never satisfies
``>=0.7.0``. ``>=0.7.0-dev`` means any build of the 0.7.0 cycle, or later.
"""
import json
import re
from pathlib import Path

from .errors import ProjectError

_NUMBER = r"(0|[1-9][0-9]*)"
_VERSION = re.compile(r"%s\.%s\.%s(?:-(?:(dev)|(preview|rc)\.%s))?" % ((_NUMBER,) * 4))
_STAGES = {"dev": 0, "preview": 1, "rc": 2, None: 3}

# The C++ build compiles this and the version into the binary, NUL-terminated
# (src/McRogueFaceVersion.h: keep the two in step).
BINARY_MARKER = b"MCRF_ENGINE_VERSION="


def key(version):
    """The sort key of a version, or None if the string is not one."""
    m = _VERSION.fullmatch(version)
    if not m:
        return None
    major, minor, patch, dev, stage, number = m.groups()
    return (int(major), int(minor), int(patch), _STAGES[dev or stage], int(number or 0))


class Requirement:
    """The value of `engine-version`: "X.Y.Z" (exactly that version) or ">=X.Y.Z"."""

    def __init__(self, text):
        self.text = text
        self.minimum = text.startswith(">=")
        self.version = text[2:].strip() if self.minimum else text
        self.key = key(self.version)
        if self.key is None:
            raise ProjectError('engine-version is %r; write "0.7.0" for exactly that version or '
                               '">=0.7.0" for that version or newer (pre-releases: 0.7.0-dev, '
                               '0.7.0-preview.1, 0.7.0-rc.1)' % text)

    def __str__(self):
        return self.text

    def satisfied_by(self, version):
        """(True or False, a note on a development build or None)."""
        have = key(version)
        if have is None:
            return False, "%r is not a version this mcrf_project knows how to compare" % version
        if not self.minimum:
            return have == self.key, None
        if have >= self.key:
            return True, None
        if have[:3] == self.key[:3] and have[3] == _STAGES["dev"]:
            cycle = "%d.%d.%d" % have[:3]
            if self.key[3] == _STAGES[None]:
                return False, ("%s is a development build from before %s was released; "
                               "engine-version = \">=%s\" accepts it" % (version, cycle, version))
            return True, ("%s is a development build, and its version does not say whether it is "
                          "older or newer than %s" % (version, self.version))
        return False, None


def binary_version(binary):
    """The version compiled into an engine binary, or None (0.7.0-preview.3 and older do
    not carry it)."""
    found = set(re.findall(re.escape(BINARY_MARKER) + rb"([0-9A-Za-z.-]+)\0",
                           Path(binary).read_bytes()))
    if len(found) > 1:
        raise ProjectError("%s names more than one engine version: %s"
                           % (binary, ", ".join(sorted(f.decode() for f in found))))
    return found.pop().decode() if found else None


def release_version(engine_dir):
    """The version an extracted engine release's API manifest records, or None."""
    path = Path(engine_dir) / "docs" / "manifest.json"
    if not path.is_file():
        return None
    try:
        return json.loads(path.read_text(encoding="utf-8"))["version"]
    except (ValueError, KeyError, TypeError) as exc:
        raise ProjectError("%s does not say the engine's version (%r)" % (path, exc))


def source_version(root):
    """The version of the engine a source tree builds: MCRFPY_VERSION in its header."""
    path = Path(root) / "src" / "McRogueFaceVersion.h"
    if not path.is_file():
        return None
    m = re.search(r'^#define MCRFPY_VERSION "(.*)"$', path.read_text(encoding="utf-8"), re.M)
    return m.group(1) if m else None
