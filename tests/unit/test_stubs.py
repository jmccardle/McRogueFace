#!/usr/bin/env python3
"""Test that type stubs are correctly formatted and usable."""

import os
import sys
import ast

import mcrfpy

# The stub lives in the repo, but tests run with cwd=build/. Anchor on this file.
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
STUB_PATH = os.path.join(REPO_ROOT, 'stubs', 'mcrfpy.pyi')

def read_stub():
    with open(STUB_PATH, 'r') as f:
        return f.read()

def test_stub_syntax():
    """Test that the stub file has valid Python syntax."""
    if not os.path.exists(STUB_PATH):
        print(f"ERROR: Stub file not found at {STUB_PATH}")
        return False

    try:
        content = read_stub()

        # Parse the stub file
        tree = ast.parse(content)
        print(f"OK  Stub file has valid Python syntax ({len(content)} bytes)")

        # Count definitions
        classes = [node for node in ast.walk(tree) if isinstance(node, ast.ClassDef)]
        functions = [node for node in ast.walk(tree) if isinstance(node, ast.FunctionDef)]

        print(f"OK  Found {len(classes)} class definitions")
        print(f"OK  Found {len(functions)} function/method definitions")

        # Check for key classes (Timer/Scene are the successors to setTimer/createScene)
        class_names = {cls.name for cls in classes}
        # aliases of the same type object (`Grid = GridView`, #361)
        class_names |= {t.id for n in tree.body if isinstance(n, ast.Assign)
                        for t in n.targets if isinstance(t, ast.Name)}
        expected_classes = {'Frame', 'Caption', 'Sprite', 'Grid', 'GridView', 'GridData',
                            'Entity', 'Color', 'Vector', 'Scene', 'Timer', 'Window'}
        missing = expected_classes - class_names

        if missing:
            print(f"FAIL Missing classes: {missing}")
            return False
        else:
            print("OK  All expected classes are defined")

        # Check for key module-level functions (current API: setScene/createScene/
        # currentScene/setTimer/findAll are gone; Scene objects, Timer and find_all
        # replaced them).
        top_level_funcs = [node.name for node in tree.body if isinstance(node, ast.FunctionDef)]
        func_set = set(top_level_funcs)
        expected_funcs = {'find', 'find_all', 'step', 'get_metrics', 'set_scale', 'exit'}
        missing_funcs = expected_funcs - func_set

        if missing_funcs:
            print(f"FAIL Missing functions: {missing_funcs}")
            return False
        else:
            print("OK  All expected functions are defined")

        # Every function the stub advertises must actually exist on the module,
        # and removed APIs must not linger in the stub.
        phantom = sorted(f for f in func_set if not hasattr(mcrfpy, f))
        if phantom:
            print(f"FAIL Stub declares functions absent from mcrfpy: {phantom}")
            return False
        print(f"OK  All {len(func_set)} stub functions exist on the mcrfpy module")

        phantom_classes = sorted(c for c in expected_classes if not hasattr(mcrfpy, c))
        if phantom_classes:
            print(f"FAIL Stub declares classes absent from mcrfpy: {phantom_classes}")
            return False
        print("OK  All expected stub classes exist on the mcrfpy module")

        return True

    except SyntaxError as e:
        print(f"FAIL Syntax error in stub file: {e}")
        return False

def test_type_annotations():
    """Test that type annotations are present and well-formed."""
    content = read_stub()

    # Check for proper type imports
    if 'from typing import' not in content:
        print("FAIL Missing typing imports")
        return False
    else:
        print("OK  Has typing imports")

    # Optional/Union/@overload are nice-to-haves; the generator currently emits
    # PEP 604 unions ("int | None") instead, so these are informational only.
    for marker, label in (('Optional[', 'Optional type hints'),
                          ('Union[', 'Union type hints'),
                          ('@overload', '@overload decorators')):
        if marker in content:
            print(f"OK  Uses {label}")

    # Check return type annotations
    if '-> None:' in content and '-> int:' in content and '-> str:' in content:
        print("OK  Has return type annotations")
    else:
        print("FAIL Missing some return type annotations")
        return False

    return True

def test_docstrings():
    """Test that docstrings are preserved in stubs."""
    content = read_stub()

    # Count docstrings
    docstring_count = content.count('"""')
    if docstring_count > 10:  # Should have many docstrings
        print(f"OK  Found {docstring_count // 2} docstrings")
    else:
        print(f"FAIL Too few docstrings found: {docstring_count // 2}")
        return False

    # Check for specific docstrings (module, class, method)
    ok = True
    for needle, label in (
        ('Type stubs for McRogueFace Python API', 'Module docstring'),
        ('A rectangular frame UI element', 'Frame class docstring'),
        ('Render the current state and save it', 'Method docstring'),
    ):
        if needle in content:
            print(f"OK  {label} present")
        else:
            print(f"FAIL {label} missing")
            ok = False

    return ok

def test_automation_module():
    """Test that automation module is properly defined."""
    content = read_stub()

    # The generator emits the submodule as a _automation_module class plus an
    # `automation:` module-level binding.
    if 'class _automation_module:' in content and 'automation: _automation_module' in content:
        print("OK  automation submodule defined")
    else:
        print("FAIL automation submodule missing")
        return False

    # Check for key automation methods
    automation_methods = ['screenshot', 'click', 'moveTo', 'keyDown', 'typewrite']
    missing = []
    for method in automation_methods:
        if f'def {method}' not in content:
            missing.append(method)
        elif not hasattr(mcrfpy.automation, method):
            missing.append(method + " (stubbed but absent from mcrfpy.automation)")

    if missing:
        print(f"FAIL Missing automation methods: {missing}")
        return False
    else:
        print("OK  All key automation methods defined")

    return True

# #611: classes whose stubs must be fully typed: every member the class defines (not the
# shared Drawable surface) has a parseable signature with every parameter and the return
# typed, and every property a declared type. Add a class here once its docstrings are typed.
STRICT_CLASSES = ("Viewport3D", "Entity3D", "Model3D", "Billboard", "VoxelGrid",
                  "VoxelRegion", "EntityCollection3D", "EntityCollection3DIter",
                  "VoxelPoint", "Keyboard",
                  "Theme", "Button", "TextInput", "TextArea", "Panel", "ScrollView",
                  "TreeNode", "TreeNodeChildren", "TreeView",
                  "Window", "Capabilities", "Audio", "SceneTransition")


def load_generator():
    sys.path.insert(0, os.path.join(REPO_ROOT, "tools"))
    import generate_stubs_v2 as gen
    return gen


def test_complete():
    """Every public mcrfpy name, and every internal type the API returns, is declared,
    and nothing shadows the generated stub (#611)."""
    ok = True
    # A package stubs/mcrfpy/ wins over stubs/mcrfpy.pyi in every type checker: a stale
    # hand-written one hid the 3D classes and mcrfpy.keyboard from editors.
    for shadow in ("stubs/mcrfpy", "docs/stubs"):
        if os.path.exists(os.path.join(REPO_ROOT, shadow)):
            print(f"FAIL {shadow} exists and shadows or contradicts stubs/mcrfpy.pyi")
            ok = False
    tree = ast.parse(read_stub())
    declared = {n.name for n in tree.body if isinstance(n, (ast.ClassDef, ast.FunctionDef))}
    declared |= {n.target.id for n in tree.body
                 if isinstance(n, ast.AnnAssign) and isinstance(n.target, ast.Name)}
    declared |= {t.id for n in tree.body if isinstance(n, ast.Assign)
                 for t in n.targets if isinstance(t, ast.Name)}
    gen = load_generator()
    classes, functions, _constants, submodules, dynamic = gen.classify_module()
    internal = gen.internal_types(classes)
    wanted = set(classes) | set(functions) | set(submodules) | set(dynamic) | set(internal)
    missing = sorted(wanted - declared)
    if missing:
        print(f"FAIL stub lacks: {missing} (regenerate: tools/generate_all_docs.sh)")
        ok = False
    else:
        print(f"OK  all {len(wanted)} public names and internal types are declared")
    return ok


def test_strict_classes():
    gen = load_generator()
    classes, *_ = gen.classify_module()
    everything = dict(classes)
    everything.update(gen.internal_types(classes))
    # The surface every drawable shares (pos, x, on_enter, animate, ...): its docstrings
    # come from the common drawable code, not from these classes.
    drawable_surface = (set(dir(mcrfpy.Frame)) & set(dir(mcrfpy.Caption))
                        & set(dir(mcrfpy.Sprite)) & set(dir(mcrfpy.Circle)))
    ok = True
    for name in STRICT_CLASSES:
        cls = everything[name]
        gen.FALLBACKS.clear()
        gen.UNTYPED.clear()
        gen.emit_class(name, cls)
        own = {f"{name}.{m}" for m in vars(cls) if m not in drawable_surface or m == "__init__"}
        bad = [m for m in gen.FALLBACKS + gen.UNTYPED if m in own]
        if f"{name}.__init__" in bad:
            try:
                cls()
            except TypeError:
                bad.remove(f"{name}.__init__")  # not constructible: no signature to give
        for pname, attr in vars(cls).items():
            if pname in drawable_surface or not gen.is_property_descriptor(attr):
                continue
            doc = attr.__doc__ or ""
            # "(Any)" written in the docstring is a type (TreeNode.data holds any object).
            if gen.property_type_hint(doc) == "Any" and "(Any" not in doc:
                bad.append(f"{name}.{pname} (property type)")
        if bad:
            print(f"FAIL {name}: untyped in the docstring: {sorted(set(bad))}")
            ok = False
        else:
            print(f"OK  {name} is fully typed")
    return ok


def main():
    """Run all stub tests."""
    print("Type Stub Validation Tests")
    print("==========================\n")
    
    all_passed = True
    
    print("1. Syntax Test:")
    if not test_stub_syntax():
        all_passed = False
    print()
    
    print("2. Type Annotations Test:")
    if not test_type_annotations():
        all_passed = False
    print()
    
    print("3. Docstrings Test:")
    if not test_docstrings():
        all_passed = False
    print()
    
    print("4. Automation Module Test:")
    if not test_automation_module():
        all_passed = False
    print()
    
    print("5. Completeness Test (#611):")
    if not test_complete():
        all_passed = False
    print()

    print("6. Fully typed classes (#611):")
    if not test_strict_classes():
        all_passed = False
    print()

    if all_passed:
        print("PASS - All tests passed! Type stubs are valid and complete.")
        sys.exit(0)
    else:
        print("FAIL - Some tests failed. Please review the stub file.")
        sys.exit(1)

if __name__ == '__main__':
    main()