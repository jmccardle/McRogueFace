#pragma once
// #730: the _mcrf_testhooks builtin module (tests only): see TestHooks.cpp. Empty unless the build
// is configured with -DMCRF_TEST_HOOKS=ON: a release binary must not contain the module's name.
#ifdef MCRF_TEST_HOOKS
#include "Python.h"

namespace mcrf {
namespace testhooks {
// The module's name. runtime.check_no_test_hooks (src/pylib/mcrf_project/runtime.py) and
// tests/run_tests.py find a hooks build by this string in its binary: keep them in step.
inline constexpr const char* MODULE_NAME = "_mcrf_testhooks";
PyObject* PyInit();
}
}
#endif
