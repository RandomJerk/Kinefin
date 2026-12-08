#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Portable regression checks for release gates and code/documentation alignment."""
from __future__ import annotations

import importlib.util
import urllib.parse
from pathlib import Path
import re
import stat
import textwrap
import tomllib
import unittest

ROOT = Path(__file__).resolve().parents[1]


def content(path: str) -> str:
    return (ROOT / path).read_text(encoding="utf-8")


def heading_anchors(text: str) -> set[str]:
    """The anchors GitHub gives the headings of a Markdown text: lowercase, punctuation dropped, spaces as hyphens, a counter on repeats."""
    text = re.sub(r"^```.*?^```", "", text, flags=re.M | re.S)
    anchors: set[str] = set()
    seen: dict[str, int] = {}
    for heading in re.findall(r"^#{1,6} (.+?)\s*$", text, flags=re.M):
        slug = re.sub(r"[^\w\- ]", "", heading.lower()).replace(" ", "-")
        count = seen.get(slug, 0)
        seen[slug] = count + 1
        anchors.add(slug if count == 0 else f"{slug}-{count}")
    return anchors


def own_properties(text: str, start: int) -> str:
    """What sits directly in the QML block whose opening brace ends just before `start`: nested blocks, strings and comments are left out."""
    kept: list[str] = []
    depth = 1
    i = start
    while depth:
        if text.startswith("//", i):
            i = text.index("\n", i)
            continue
        if text.startswith("/*", i):
            i = text.index("*/", i) + 2
            continue
        char = text[i]
        if char in "\"'":
            i += 1
            while text[i] != char:
                i += 2 if text[i] == "\\" else 1
        elif char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
        elif depth == 1:
            kept.append(char)
        i += 1
    return "".join(kept)


LOG_CALL = re.compile(r"\bq(?:C)?(?:Debug|Info|Warning|Critical|Fatal)\b")
RAW_STRING = re.compile(r'(?<!\w)(?:u8|u|U|L)?R"([^(\s"]*)\(')
HOST_ONLY = re.compile(r"\s*(?:\(\s*\))?\s*\.\s*host\s*\(\s*\)")
BRACKETS = {"(": 1, "[": 1, "{": 1, ")": -1, "]": -1, "}": -1}


def follows_number(text: str, i: int) -> bool:
    """Whether the word that ends at `i` is a number, so that a quote there is a digit separator (`10'000`) and not a character literal (`u'x'`)."""
    start = i
    while start and (text[start - 1].isalnum() or text[start - 1] == "_"):
        start -= 1
    return start < i and text[start].isdigit()


def code_only(text: str) -> str:
    """The C++ text with its comments and the contents of its string and character literals blanked, every offset and line kept."""
    blanked = list(text)
    i = 0
    while i < len(text):
        if text.startswith("//", i):
            start, end = i, text.find("\n", i)
            end = resume = len(text) if end < 0 else end
        elif text.startswith("/*", i):
            start, end = i, text.index("*/", i) + 2
            resume = end
        elif raw := RAW_STRING.match(text, i):
            start, end = raw.end(), text.index(f"){raw[1]}\"", raw.end())
            resume = end + len(raw[1]) + 2
        elif text[i] == '"' or (text[i] == "'" and not follows_number(text, i)):
            start = end = i + 1
            while text[end] != text[i]:
                end += 2 if text[end] == "\\" else 1
            resume = end + 1
        else:
            i += 1
            continue
        for k in range(start, end):
            if blanked[k] != "\n":
                blanked[k] = " "
        i = resume
    return "".join(blanked)


def log_statements(code: str) -> list[tuple[int, str]]:
    """Each logging call of blanked C++ code with its arguments, up to the end of its statement, and the line it starts on."""
    statements = []
    for call in LOG_CALL.finditer(code):
        depth, end = 0, call.end()
        while end < len(code) and depth >= 0 and not (depth == 0 and code[end] == ";"):
            depth += BRACKETS.get(code[end], 0)
            end += 1
        statements.append((code.count("\n", 0, call.start()) + 1, code[call.start():end]))
    return statements


def logged_urls_and_bodies(statement: str) -> list[str]:
    """The words of a logging statement that name a URL, unless only its host is taken, read a body with readAll, or take an errorString, which for a network reply quotes the whole URL."""
    return [word[0] for word in re.finditer(r"\w+", statement)
            if word[0] in ("readAll", "errorString") or ("url" in word[0].lower() and not HOST_ONLY.match(statement, word.end()))]


def unexplained_qmllint_disables(text: str) -> list[int]:
    """The lines of `qmllint disable` comments whose comment block gives no reason (a line that is no qmllint directive) or no Qt version."""
    lines = text.splitlines()
    bad = []
    for number, line in enumerate(lines):
        if not re.match(r"\s*//\s*qmllint disable\b", line):
            continue
        start = number
        while start > 0 and lines[start - 1].lstrip().startswith("//"):
            start -= 1
        block = [entry.strip() for entry in lines[start:number + 1]]
        has_reason = any(not re.match(r"//\s*qmllint (disable|enable)\b", entry) for entry in block)
        if not has_reason or not re.search(r"\bQt \d+\.\d+", " ".join(block)):
            bad.append(number + 1)
    return bad


class RepoConsistency(unittest.TestCase):
    def test_mpris_and_sandbox_scope(self) -> None:
        manifest = content("build/flatpak/io.github.the_beper.Kinefin.yml")
        self.assertNotIn("--system-talk-name", manifest)
        self.assertIn("--own-name=org.mpris.MediaPlayer2.Kinefin.*", manifest)
        self.assertNotIn("kwalletd6", manifest)
        self.assertIn("--env=QTKEYCHAIN_BACKEND=libsecret", manifest)
        self.assertNotIn("  - --filesystem=home", manifest)

    def test_jellyfin_uri_handler_is_declared_consistently(self) -> None:
        desktop = content("data/io.github.the_beper.Kinefin.desktop")
        metainfo = content("data/io.github.the_beper.Kinefin.metainfo.xml")
        self.assertIn("MimeType=x-scheme-handler/jellyfin;", desktop)
        self.assertIn("Exec=kinefin %u", desktop)
        self.assertIn("<mediatype>x-scheme-handler/jellyfin</mediatype>", metainfo)
        self.assertNotIn("x-scheme-handler/http;", desktop)
        self.assertNotIn("x-scheme-handler/https;", desktop)

    def test_the_desktop_entry_names_the_window_class_of_the_app_id(self) -> None:
        # Wayland compositors match the window to the entry by app id, and quick-sharun writes the binary name when the key is missing
        desktop = content("data/io.github.the_beper.Kinefin.desktop")
        self.assertIn("\nStartupWMClass=io.github.the_beper.Kinefin\n", desktop)
        self.assertIn('setDesktopFileName(QStringLiteral("io.github.the_beper.Kinefin"))', content("src/main.cpp"))

    def test_every_icon_opens_its_svg_element_within_the_mime_sniffing_window(self) -> None:
        # gdk-pixbuf, and so GNOME Shell, takes a file for SVG only when shared-mime-info finds "<svg" in its first 256 bytes; a comment above the element pushed it past that, and GNOME showed no app icon
        icons = sorted((ROOT / "data/icons").rglob("*.svg")) + sorted((ROOT / "src/qml/icons").rglob("*.svg"))
        self.assertTrue(icons)
        for icon in icons:
            with self.subTest(icon=icon.relative_to(ROOT)):
                self.assertIn(b"<svg", icon.read_bytes()[:256])

    def test_all_qml_messages_are_in_committed_catalogs(self) -> None:
        potfiles = set(content("po/POTFILES.in").splitlines())
        self.assertIn("src/qml/Main.qml", potfiles)
        messages: set[tuple[str, str | None]] = set()
        for path in sorted((ROOT / "src/qml").glob("*.qml")):
            relative = path.relative_to(ROOT).as_posix()
            qml = content(relative)
            # Context is part of the gettext identity: a translation without the
            # matching KI18n.i18nc context is not used at runtime.
            found = {(msgid, None) for msgid in re.findall(r'\bKI18n\.i18n\("([^"\\]+)"', qml)}
            found |= {(msgid, context) for context, msgid in
                      re.findall(r'\bKI18n\.i18nc\("([^"\\]+)"\s*,\s*"([^"\\]+)"', qml)}
            found |= {(msgid, None) for msgid in
                      re.findall(r'\bKI18n\.i18np\("([^"\\]+)"\s*,\s*"[^"\\]+"', qml)}
            found |= {(msgid, context) for context, msgid in
                      re.findall(r'\bKI18n\.i18ncp\("([^"\\]+)"\s*,\s*"([^"\\]+)"\s*,\s*"[^"\\]+"', qml)}
            # A page with translatable strings must be extracted, or its strings never reach a catalog.
            self.assertTrue(not found or relative in potfiles, relative)
            messages |= found
        self.assertGreaterEqual(len(messages), 6)
        spec = importlib.util.spec_from_file_location("kinefin_po", ROOT / "scripts/po.py")
        assert spec and spec.loader
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        for lang in ("en", "it"):
            with self.subTest(lang=lang):
                keys = module.message_keys(ROOT / "po" / f"{lang}.po")
                self.assertTrue(messages <= keys, messages - keys)
                self.assertEqual(module.pending(lang), [])

    def test_every_kirigami_dialog_has_the_shared_title_bar(self) -> None:
        # The header Kirigami.Dialog brings ignores the padding for the top and the bottom, so every dialog takes DialogTitleBar to look like the others
        seen: set[str] = set()
        missing = []
        for path in sorted((ROOT / "src/qml").glob("*.qml")):
            relative = path.relative_to(ROOT).as_posix()
            qml = content(relative)
            for match in re.finditer(r"\bKirigami\.Dialog\s*\{", qml):
                seen.add(relative)
                has_bar = re.search(r"\bheader:\s*DialogTitleBar\b", own_properties(qml, match.end()))
                if not has_bar:
                    line = qml.count("\n", 0, match.start()) + 1
                    missing.append(f"{relative}:{line}")
        self.assertIn("src/qml/FilterDialog.qml", seen)
        self.assertEqual(missing, [])

    def test_d_f_checkboxes_do_not_mutate_drafts_on_programmatic_sync(self) -> None:
        # AbstractButton.toggled fires on any checked change, including a
        # property binding refresh. Only an actual user click may mutate the
        # filter draft or toggle the wrapping preference delegate.
        for file, start in (
            ("src/qml/FilterDialog.qml", "component OptionRow:"),
            ("src/qml/UserPreferencesForm.qml", "component LibraryCheckRow:"),
        ):
            with self.subTest(file=file):
                body = content(file).split(start, 1)[1]
                checkbox = body.split("Controls.CheckBox {", 1)[1].split("Controls.Label {", 1)[0]
                self.assertIn("onClicked:", checkbox)
                self.assertNotIn("onToggled:", checkbox)

    def test_reuse_configuration_and_license_texts(self) -> None:
        settings = tomllib.loads(content("REUSE.toml"))
        self.assertEqual(settings["version"], 1)
        self.assertTrue((ROOT / "LICENSES/GPL-3.0-or-later.txt").is_file())
        self.assertTrue((ROOT / "LICENSES/CC0-1.0.txt").is_file())
        self.assertTrue(any(a.get("SPDX-License-Identifier") == "CC0-1.0" and
                            "metainfo.xml" in a.get("path", "") for a in settings["annotations"]))

    def test_directly_invoked_shell_scripts_are_executable(self) -> None:
        scripts = (
            "build/build-env.sh", "build/check.sh", "build/build-dir.sh", "build/stress.sh", "build/ci/changes.sh",
            "build/flatpak/build-flatpak.sh", "build/flatpak/test-flatpak.sh", "po/extract.sh",
            "build/release/simulate.sh", "build/release/export-flatpak-commits.sh", "build/release/prepare-flatpak-repo.sh",
            "build/release/sign-flatpak-repo.sh", "build/release/finish-flatpak-repo.sh", "build/release/check-flatpak-bundle.sh",
            "build/release/pull-pinned-image.sh", "build/release/place-leg-file.sh", "build/release/version-bump.sh",
            "build/flatpak/publish-repo.sh", "build/flatpak/write-site-files.sh", "build/flatpak/test-repo-update.sh",
            "build/release/testdata/fake-flatpak", "build/release/testdata/fake-gh", "build/release/testdata/fake-ostree",
        )
        for name in scripts:
            with self.subTest(script=name):
                self.assertTrue((ROOT / name).stat().st_mode & stat.S_IXUSR,
                                f"{name} must be executable in a checkout; CI calls it directly")

    def test_documentation_local_links_are_resolvable(self) -> None:
        """Regression against missing files and headings behind the links of the root documentation, docs/ and the release tooling documents."""
        broken = []
        for document in [*ROOT.glob("*.md"), *ROOT.glob("docs/*.md"), *ROOT.glob("build/release/*.md")]:
            for target in re.findall(r"(?<!!)\[[^\]]*\]\(([^)]+)\)", document.read_text(encoding="utf-8")):
                if target.startswith(("http:", "https:", "mailto:")):
                    continue
                relative, _, fragment = target.partition("#")
                resolved = document.parent / urllib.parse.unquote(relative) if relative else document
                if not resolved.exists():
                    broken.append(f"{document.relative_to(ROOT)} -> {target}")
                elif fragment and resolved.suffix == ".md" and fragment not in heading_anchors(resolved.read_text(encoding="utf-8")):
                    broken.append(f"{document.relative_to(ROOT)} -> {target}")
        self.assertEqual(broken, [])

    def test_documentation_images_exist(self) -> None:
        """The pictures of the root documentation and docs/ (Markdown images, and src or srcset of HTML) are files of the checkout."""
        missing = []
        for document in [*ROOT.glob("*.md"), *ROOT.glob("docs/*.md")]:
            text = document.read_text(encoding="utf-8")
            targets = re.findall(r"!\[[^\]]*\]\(([^)\s]+)", text) + re.findall(r"""(?:src|srcset)=["']([^"']+)["']""", text)
            for target in targets:
                if target.startswith(("http:", "https:")):
                    continue
                if not (document.parent / urllib.parse.unquote(target)).exists():
                    missing.append(f"{document.relative_to(ROOT)} -> {target}")
        self.assertEqual(missing, [])

    def test_ci_and_local_checks_share_check_sh(self) -> None:
        workflow = content(".github/workflows/ci.yml")
        self.assertIn("run: build/check.sh gates", workflow)
        self.assertIn("run: build/check.sh build", workflow)
        script = content("build/check.sh")
        for check in ("po/extract.sh --check", "po.py status --strict", "reuse lint",
                      "discover -s tests -p", "discover -s tests/tooling -p"):
            with self.subTest(check=check):
                self.assertIn(check, script)

    def test_every_python_test_is_discovered(self) -> None:
        """check.sh discovers tests/ and tests/tooling/ only, and neither is a package, so a test file anywhere else would never run."""
        stray = [path.relative_to(ROOT).as_posix() for path in sorted((ROOT / "tests").rglob("test_*.py"))
                 if path.parent not in (ROOT / "tests", ROOT / "tests/tooling")]
        self.assertEqual(stray, [])
        self.assertFalse((ROOT / "tests/tooling/__init__.py").exists(), "as a package, the first discover run would descend into it and run its tests twice")

    def test_build_env_keeps_caches_out_of_the_checkout(self) -> None:
        script = content("build/build-env.sh")
        self.assertIn("-e XDG_CACHE_HOME=/buildtmp/", script)
        self.assertIn("-e PYTHONDONTWRITEBYTECODE=1", script)

    def test_the_cppcheck_gate_can_fail(self) -> None:
        """One cppcheck run with every severity fails the check on any finding, and the ids it switches off are the ones CONTRIBUTING explains, over the same part of the tree."""
        script = content("build/check.sh").replace("\\\n", " ")
        runs = [line.strip() for line in script.splitlines() if line.strip().startswith("cppcheck ")]
        self.assertEqual(len(runs), 1, runs)
        for flag in ("--enable=style", "--error-exitcode=1", "--inline-suppr"):
            self.assertIn(flag, runs[0])
        suppressions = re.findall(r"--suppress=(\w+)(:\S+?)?['\s]", runs[0])
        self.assertTrue(all(scope in ("", ":tests/*") for _, scope in suppressions), suppressions)
        switched_off = {(name, "tests/" if scope else "everywhere") for name, scope in suppressions}
        guide = content("CONTRIBUTING.md")
        table = guide[guide.index("| Id | Where | Why it is off |"):].split("\n\n", 1)[0].splitlines()[2:]
        documented = set()
        for row in table:
            ids, where = row.split("|")[1:3]
            documented |= {(name, where.strip().strip("`")) for name in re.findall(r"`(\w+)`", ids)}
        self.assertEqual(switched_off, documented)

    def test_every_qmllint_suppression_gives_a_reason_and_a_qt_version(self) -> None:
        """A `qmllint disable` is only for a named gap of a Qt version: the comment block above it says which, and the check can fail."""
        self.assertIn("MaxWarnings=0", content("src/qml/.qmllint.ini").splitlines())
        found = {path: unexplained_qmllint_disables(path.read_text(encoding="utf-8")) for path in (ROOT / "src/qml").glob("*.qml")}
        self.assertEqual({path.name: lines for path, lines in found.items() if lines}, {})
        self.assertEqual(unexplained_qmllint_disables("// qmllint disable unresolved-type\nx\n"), [1])
        self.assertEqual(unexplained_qmllint_disables("// A gap\n// qmllint disable unresolved-type\nx\n"), [2])
        self.assertEqual(unexplained_qmllint_disables("// Not typed in Qt 6.10\n// qmllint disable unresolved-type\nx\n"), [])

    def test_every_cpp_test_is_registered_in_cmake(self) -> None:
        """A tests/test_<name>.cpp that no CMake call builds would never run."""
        cmake = content("CMakeLists.txt")
        unregistered = [path.name for path in sorted((ROOT / "tests").glob("test_*.cpp"))
                        if f"kinefin_add_test({path.stem.removeprefix('test_')} " not in cmake and f"add_executable({path.stem} " not in cmake]
        self.assertEqual(unregistered, [])

    def test_no_log_line_carries_a_url_or_a_body(self) -> None:
        """No logging call of src/ passes a URL (its host alone is fine) or a body read with readAll: redactSecrets masks only the secrets it knows, so it is not the first defence."""
        statements = []
        for path in sorted((ROOT / "src").rglob("*")):
            if path.suffix in (".cpp", ".h"):
                relative = path.relative_to(ROOT).as_posix()
                statements += [(f"{relative}:{line}", statement) for line, statement in log_statements(code_only(content(relative)))]
        self.assertGreater(len(statements), 100, "the scan no longer finds the logging calls")
        flagged = [f"{where}: {words}" for where, statement in statements if (words := logged_urls_and_bodies(statement))]
        self.assertEqual(flagged, [])

    def test_the_log_line_rule_can_fail(self) -> None:
        code = code_only(textwrap.dedent('''
            qCWarning(apiLog) << "failed;" << reply->url()
                              << reply->error();
            qDebug("%s", reply->readAll().constData());
            qCInfo(imageLog) << "refused" << request.url().host();
            qCDebug(apiLog) << "url() readAll" << R"x(url";)x" << u'u' << 1'000; // reply->url()
            qWarning() << m_baseUrl; /* qWarning() << url; */
            qCWarning(apiLog) << "failed" << finished->errorString();
        '''))
        flagged = [(line, words) for line, statement in log_statements(code) if (words := logged_urls_and_bodies(statement))]
        self.assertEqual(flagged, [(2, ["url"]), (4, ["readAll"]), (7, ["m_baseUrl"]), (8, ["errorString"])])


if __name__ == "__main__":
    unittest.main()
