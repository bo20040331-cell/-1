#!/usr/bin/env python3
"""Unit tests for tools/check_rules.py (standard library only).

Each test builds a tiny repository in a temporary folder and calls one of
the rule functions directly. The last test runs all three rules against the
real repository root (the folder above tools/), which is what CI enforces.
"""

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_rules  # noqa: E402  (needs the sys.path entry above)

REPO_ROOT = Path(__file__).resolve().parent.parent
COMMIT = "19edd538429c93d277bf95b55aaa7e3eb545f951"


class TempRepoTestCase(unittest.TestCase):
    def setUp(self):
        self._temp = tempfile.TemporaryDirectory()
        self.root = Path(self._temp.name)

    def tearDown(self):
        self._temp.cleanup()

    def write(self, relative_path, text):
        path = self.root / relative_path
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return path

    def write_deps(self, declares, licenses, variables=""):
        self.write(
            "cmake/AuroraDependencies.cmake",
            "include(FetchContent)\n" + variables + declares,
        )
        self.write("docs/THIRD_PARTY_LICENSES.md", licenses)


class TracktionRuleTests(TempRepoTestCase):
    def test_core_engine_src_header_may_include_tracktion(self):
        self.write(
            "core/engine/src/EngineHostImpl.h",
            "#include <tracktion_engine/tracktion_engine.h>\n"
            "namespace tracktion { inline namespace engine { class Engine; } }\n"
            "tracktion::Engine* engine = nullptr;\n",
        )
        self.assertEqual(check_rules.check_tracktion(self.root), [])

    def test_core_engine_cpp_may_include_tracktion(self):
        self.write(
            "core/engine/src/EngineHost.cpp",
            "#include <tracktion_engine/tracktion_engine.h>\n"
            "tracktion::Engine* engine = nullptr;\n",
        )
        self.assertEqual(check_rules.check_tracktion(self.root), [])

    def test_header_outside_engine_includes_tracktion(self):
        self.write(
            "core/agent/include/aurora/agent/Agent.h",
            "#include <tracktion_engine/tracktion_engine.h>\n",
        )
        violations = check_rules.check_tracktion(self.root)
        self.assertTrue(violations)
        self.assertTrue(violations[0].startswith("[TRACKTION] "))

    def test_apps_cpp_must_not_use_tracktion(self):
        self.write(
            "apps/desktop/Source/Thing.cpp",
            "void f() { te::Edit* edit = nullptr; }\n",
        )
        self.assertTrue(check_rules.check_tracktion(self.root))

    def test_tests_cpp_must_not_include_tracktion(self):
        self.write(
            "tests/engine/Something.cpp",
            "#include <tracktion_engine/tracktion_engine.h>\n",
        )
        self.assertTrue(check_rules.check_tracktion(self.root))

    def test_using_namespace_te_and_cxx_files_are_caught(self):
        self.write("apps/desktop/Source/Thing.cxx", "using namespace te;\n")
        self.assertTrue(check_rules.check_tracktion(self.root))

    def test_header_with_utf8_bom_still_catches_include(self):
        path = self.root / "core/agent/Bom.h"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(
            "#include <tracktion_engine/tracktion_engine.h>\n",
            encoding="utf-8-sig",
        )
        self.assertTrue(check_rules.check_tracktion(self.root))

    def test_comments_and_strings_are_ignored(self):
        self.write(
            "core/engine/include/aurora/engine/EditSession.h",
            "// tracktion::Engine 的註解\n"
            "/* 跨行\n"
            "   tracktion::x */\n"
            'static constexpr const char* editFileName = "edit.tracktionedit";\n',
        )
        self.assertEqual(check_rules.check_tracktion(self.root), [])


class DepsRuleTests(TempRepoTestCase):
    def test_full_hash_with_registered_name_passes(self):
        self.write_deps(
            "FetchContent_Declare(foo_bar\n"
            "    GIT_REPOSITORY https://example.com/foo.git\n"
            "    GIT_TAG " + COMMIT + ")\n",
            "# Foo Bar\n\n| Foo Bar | `" + COMMIT + "` | MIT |\n",
        )
        self.assertEqual(check_rules.check_deps(self.root), [])

    def test_version_tag_with_registered_name_passes(self):
        self.write_deps(
            "FetchContent_Declare(foo_bar\n"
            "    GIT_TAG v1.2.3)\n",
            "# Foo Bar\n\n`v1.2.3`\n",
        )
        self.assertEqual(check_rules.check_deps(self.root), [])

    def test_moving_branch_is_a_violation(self):
        self.write_deps(
            "FetchContent_Declare(foo_bar\n"
            "    GIT_TAG main)\n",
            "# Foo Bar\n\nmain\n",
        )
        self.assertTrue(check_rules.check_deps(self.root))

    def test_resolved_variable_missing_from_licenses_is_a_violation(self):
        self.write_deps(
            "FetchContent_Declare(foo_bar\n"
            "    GIT_TAG ${AURORA_FOO_TAG})\n",
            "# Foo Bar\n\nNo version listed.\n",
            variables='set(AURORA_FOO_TAG "v1.2.3")\n',
        )
        violations = check_rules.check_deps(self.root)
        self.assertTrue(violations)
        self.assertIn("v1.2.3", violations[0])

    def test_unregistered_name_is_a_violation(self):
        self.write_deps(
            "FetchContent_Declare(mystery_lib\n"
            "    GIT_TAG " + COMMIT + ")\n",
            "# Something else\n\n`" + COMMIT + "`\n",
        )
        violations = check_rules.check_deps(self.root)
        self.assertTrue(violations)
        self.assertTrue(any("mystery_lib" in v for v in violations))


class HonestyRuleTests(TempRepoTestCase):
    def test_verified_on_windows_is_a_violation(self):
        self.write("README.md", "Verified on Windows by the developer\n")
        self.assertTrue(check_rules.check_honesty(self.root))

    def test_never_write_verified_on_windows_passes(self):
        self.write("README.md", "Never write verified on Windows\n")
        self.assertEqual(check_rules.check_honesty(self.root), [])

    def test_ipad_hardware_claim_is_a_violation(self):
        self.write("docs/BUILD_IPADOS.md", "已在 iPad 實機驗證\n")
        self.assertTrue(check_rules.check_honesty(self.root))

    def test_not_yet_tested_on_ipad_passes(self):
        self.write("docs/BUILD_IPADOS.md", "尚未在 iPad 實機驗證\n")
        self.assertEqual(check_rules.check_honesty(self.root), [])

    def test_unrelated_negation_elsewhere_in_the_line_does_not_excuse_a_claim(self):
        self.write("README.md", "尚未完成其他驗收；Verified on Windows\n")
        self.assertTrue(check_rules.check_honesty(self.root))
        self.write("README.md", "No bugs found, verified on Windows.\n")
        self.assertTrue(check_rules.check_honesty(self.root))

    def test_windows_hardware_test_done_word_order_is_a_violation(self):
        self.write("README.md", "Windows 實機測試已完成\n")
        self.assertTrue(check_rules.check_honesty(self.root))

    def test_qualifier_in_the_same_clause_still_passes(self):
        self.write("README.md", "目前只有 CI 編譯，尚未在 Windows 實機測試完成\n")
        self.assertEqual(check_rules.check_honesty(self.root), [])

    def test_agents_md_is_not_checked(self):
        self.write("AGENTS.md", "Verified on Windows by the developer\n")
        self.assertEqual(check_rules.check_honesty(self.root), [])

    def test_claude_md_is_not_checked(self):
        self.write("CLAUDE.md", "Verified on Windows by the developer\n")
        self.assertEqual(check_rules.check_honesty(self.root), [])


class RealRepositoryTests(unittest.TestCase):
    def test_current_repository_passes_all_rules(self):
        self.assertEqual(check_rules.check_tracktion(REPO_ROOT), [])
        self.assertEqual(check_rules.check_deps(REPO_ROOT), [])
        self.assertEqual(check_rules.check_honesty(REPO_ROOT), [])


if __name__ == "__main__":
    unittest.main()
