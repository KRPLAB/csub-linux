#!/usr/bin/env python3
"""Testes automatizados da integracao com o Nemo (.nemo_action, installer e helper)."""

from __future__ import annotations

import importlib.util
import json
import os
import stat
import subprocess
import sys
import tempfile
from pathlib import Path

import gi

gi.require_version("GLib", "2.0")
from gi.repository import GLib  # noqa: E402

TESTS_DIR = Path(__file__).resolve().parent
REPO_ROOT = TESTS_DIR.parent
NEMO_DIR = REPO_ROOT / "integrations" / "nemo"
ACTIONS_DIR = NEMO_DIR / "actions"
HELPER_SCRIPT = NEMO_DIR / "legendas-nemo.py"
INSTALLER_SCRIPT = NEMO_DIR / "install-nemo.py"


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, str(path))
    assert spec is not None and spec.loader is not None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def validate_nemo_tree_node(node: dict) -> None:
    """Replica as regras de validacao de nemo_action_layout_editor.py."""
    assert "uuid" in node and "type" in node
    assert isinstance(node["uuid"], str) and node["uuid"] != ""
    assert node["type"] in ("action", "submenu", "separator")
    if "user-label" in node and node["user-label"] is not None:
        assert isinstance(node["user-label"], str) and node["user-label"] != ""
    if "user-icon" in node and node["user-icon"] is not None:
        assert isinstance(node["user-icon"], str)
    if node["type"] == "submenu":
        assert isinstance(node.get("children"), list)
        for child in node["children"]:
            validate_nemo_tree_node(child)


def test_nemo_action_files() -> None:
    expected = {
        "legendas-ptbr-best.nemo_action": ("notnone", "--mode best --lang pt-br"),
        "legendas-ptbr-top10.nemo_action": ("s", "--mode top10 --lang pt-br"),
        "legendas-ptpt-best.nemo_action": ("notnone", "--mode best --lang pt-pt"),
        "legendas-ptpt-top10.nemo_action": ("s", "--mode top10 --lang pt-pt"),
        "legendas-en-best.nemo_action": ("notnone", "--mode best --lang en"),
        "legendas-en-top10.nemo_action": ("s", "--mode top10 --lang en"),
    }

    for filename, (expected_sel, expected_flags) in expected.items():
        path = ACTIONS_DIR / filename
        assert path.is_file(), f"Arquivo ausente: {path}"
        kf = GLib.KeyFile()
        assert kf.load_from_file(str(path), GLib.KeyFileFlags.NONE)
        assert kf.has_group("Nemo Action")
        assert kf.get_string("Nemo Action", "Name").strip() != ""
        assert kf.get_string("Nemo Action", "Selection") == expected_sel
        assert kf.get_string("Nemo Action", "UriScheme") == "file"

        exec_line = kf.get_string("Nemo Action", "Exec")
        assert exec_line.startswith("<legendas-nemo/legendas-nemo.py ")
        assert expected_flags in exec_line
        assert "%F>" in exec_line

        exts = kf.get_string("Nemo Action", "Extensions")
        assert exts.endswith(";")
        ext_list = [e for e in exts.split(";") if e]
        assert "mkv" in ext_list and "mp4" in ext_list and "avi" in ext_list


def test_installer_idempotency_and_uninstall() -> None:
    with tempfile.TemporaryDirectory(prefix="legendas_nemo_install_") as tmp:
        tmp_path = Path(tmp)
        data_dir = tmp_path / "share"
        config_dir = tmp_path / "config"
        fake_bin = tmp_path / "legendas-search"
        fake_bin.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
        fake_bin.chmod(0o755)

        tree_path = config_dir / "nemo" / "actions-tree.json"
        tree_path.parent.mkdir(parents=True, exist_ok=True)
        existing_tree = {
            "toplevel": [
                {
                    "uuid": "custom-user.nemo_action",
                    "type": "action",
                    "user-label": None,
                    "user-icon": None,
                    "accelerator": None,
                },
                {
                    "uuid": "Meu Submenu",
                    "type": "submenu",
                    "user-label": "Meu Submenu",
                    "user-icon": "folder",
                    "accelerator": None,
                    "children": [],
                },
            ]
        }
        tree_path.write_text(json.dumps(existing_tree), encoding="utf-8")

        # 1a instalacao
        res1 = subprocess.run(
            [
                sys.executable,
                str(INSTALLER_SCRIPT),
                "--binary",
                str(fake_bin),
                "--data-dir",
                str(data_dir),
                "--config-dir",
                str(config_dir),
            ],
            capture_output=True,
            text=True,
            check=False,
        )
        assert res1.returncode == 0, res1.stderr

        helper_dir = data_dir / "nemo" / "actions" / "legendas-nemo"
        icons_dir = data_dir / "icons" / "hicolor" / "scalable" / "apps"
        assert (helper_dir / "legendas-search").is_file()
        assert os.access(helper_dir / "legendas-search", os.X_OK)
        assert (helper_dir / "legendas-nemo.py").is_file()
        assert os.access(helper_dir / "legendas-nemo.py", os.X_OK)
        for icon_name in ("csub-flag-pt-br.svg", "csub-flag-pt-pt.svg", "csub-flag-en.svg"):
            assert (icons_dir / icon_name).is_file()
        assert (tree_path.with_suffix(".json.bak")).is_file()

        tree_after_1 = json.loads(tree_path.read_text(encoding="utf-8"))
        for node in tree_after_1["toplevel"]:
            validate_nemo_tree_node(node)
        assert len(tree_after_1["toplevel"]) == 5  # 2 existentes + 3 submenus
        assert tree_after_1["toplevel"][0]["uuid"] == "custom-user.nemo_action"
        assert tree_after_1["toplevel"][1]["uuid"] == "Meu Submenu"
        assert tree_after_1["toplevel"][2]["user-icon"] == "csub-flag-pt-br"
        assert tree_after_1["toplevel"][3]["user-icon"] == "csub-flag-pt-pt"
        assert tree_after_1["toplevel"][4]["user-icon"] == "csub-flag-en"

        # 2a instalacao (idempotencia)
        res2 = subprocess.run(
            [
                sys.executable,
                str(INSTALLER_SCRIPT),
                "--binary",
                str(fake_bin),
                "--data-dir",
                str(data_dir),
                "--config-dir",
                str(config_dir),
            ],
            capture_output=True,
            text=True,
            check=False,
        )
        assert res2.returncode == 0, res2.stderr
        tree_after_2 = json.loads(tree_path.read_text(encoding="utf-8"))
        assert len(tree_after_2["toplevel"]) == 5

        # Desinstalacao limpa preservando itens do usuario
        res_un = subprocess.run(
            [
                sys.executable,
                str(INSTALLER_SCRIPT),
                "--uninstall",
                "--data-dir",
                str(data_dir),
                "--config-dir",
                str(config_dir),
            ],
            capture_output=True,
            text=True,
            check=False,
        )
        assert res_un.returncode == 0, res_un.stderr
        assert not helper_dir.exists()
        assert not (data_dir / "nemo" / "actions" / "legendas-ptbr-best.nemo_action").exists()
        for icon_name in ("csub-flag-pt-br.svg", "csub-flag-pt-pt.svg", "csub-flag-en.svg"):
            assert not (icons_dir / icon_name).exists()

        tree_after_un = json.loads(tree_path.read_text(encoding="utf-8"))
        assert len(tree_after_un["toplevel"]) == 2
        assert tree_after_un["toplevel"][0]["uuid"] == "custom-user.nemo_action"
        assert tree_after_un["toplevel"][1]["uuid"] == "Meu Submenu"


def write_executable(path: Path, content: str) -> None:
    path.write_text(content, encoding="utf-8")
    path.chmod(path.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


def test_helper_parsing_and_flows() -> None:
    helper = load_module("legendas_nemo", HELPER_SCRIPT)
    entries = helper.parse_tsv_top10(
        "1\t69906962\t23-10-2023\tNapoleon Dynamite (2004) [1080p BluRay x265 FreetheFish].eng.srt\n"
        "2\t66475000\t04-02-2021\tNapoleon Dynamite-English.srt\n"
    )
    assert len(entries) == 2
    assert entries[0] == (
        "1",
        "69906962",
        "23-10-2023",
        "Napoleon Dynamite (2004) [1080p BluRay x265 FreetheFish].eng.srt",
    )
    assert helper.parse_tsv_saved("SAVED\t/tmp/Filme (2004).srt\n") == ["/tmp/Filme (2004).srt"]

    with tempfile.TemporaryDirectory(prefix="legendas_nemo_ui_") as tmp:
        tmp_path = Path(tmp)
        log_file = tmp_path / "calls.log"
        fake_search = tmp_path / "fake-search"
        fake_zenity = tmp_path / "fake-zenity"
        fake_notify = tmp_path / "fake-notify"

        write_executable(
            fake_search,
            f"""#!/usr/bin/env python3
import sys
with open({str(log_file)!r}, "a", encoding="utf-8") as f:
    f.write("SEARCH:" + "|".join(sys.argv[1:]) + "\\n")
args = sys.argv[1:]
if "download-best" in args:
    if "missing.mkv" in args:
        sys.exit(0)
    print("SAVED\\t/tmp/Napoleon (2004).srt")
    sys.exit(0)
if "top10" in args:
    print("1\\t69906962\\t23-10-2023\\tNapoleon [1080p].eng.srt")
    print("2\\t66475000\\t04-02-2021\\tNapoleon-English.srt")
    sys.exit(0)
if "download-top10" in args:
    print("SAVED\\t/tmp/Napoleon(1).srt")
    print("SAVED\\t/tmp/Napoleon(2).srt")
    sys.exit(0)
sys.exit(1)
""",
        )

        write_executable(
            fake_zenity,
            f"""#!/usr/bin/env python3
import os, sys
with open({str(log_file)!r}, "a", encoding="utf-8") as f:
    f.write("ZENITY:" + "|".join(sys.argv[1:]) + "\\n")
if "--progress" in sys.argv:
    sys.stdin.read()
    sys.exit(0)
if "--list" in sys.argv:
    mode = os.environ.get("FAKE_ZENITY_LIST", "1,2")
    if mode == "CANCEL":
        sys.exit(1)
    print(mode)
    sys.exit(0)
sys.exit(0)
""",
        )

        write_executable(
            fake_notify,
            f"""#!/usr/bin/env python3
import sys
with open({str(log_file)!r}, "a", encoding="utf-8") as f:
    f.write("NOTIFY:" + "|".join(sys.argv[1:]) + "\\n")
sys.exit(0)
""",
        )

        base_env = dict(os.environ)
        base_env["LEGENDAS_SEARCH_BIN"] = str(fake_search)
        base_env["LEGENDAS_ZENITY_BIN"] = str(fake_zenity)
        base_env["LEGENDAS_NOTIFY_BIN"] = str(fake_notify)

        # Fluxo best encontrado
        r1 = subprocess.run(
            [sys.executable, str(HELPER_SCRIPT), "--mode", "best", "--lang", "en", "/tmp/Napoleon (2004).mkv"],
            env=base_env,
            capture_output=True,
            text=True,
            check=False,
        )
        assert r1.returncode == 0, r1.stderr

        # Fluxo top10 com selecao 1,2
        r2 = subprocess.run(
            [sys.executable, str(HELPER_SCRIPT), "--mode", "top10", "--lang", "en", "/tmp/Napoleon (2004).mkv"],
            env=base_env,
            capture_output=True,
            text=True,
            check=False,
        )
        assert r2.returncode == 0, r2.stderr

        # Fluxo top10 cancelado pelo usuario
        cancel_env = dict(base_env)
        cancel_env["FAKE_ZENITY_LIST"] = "CANCEL"
        r3 = subprocess.run(
            [sys.executable, str(HELPER_SCRIPT), "--mode", "top10", "--lang", "pt-br", "/tmp/Napoleon (2004).mkv"],
            env=cancel_env,
            capture_output=True,
            text=True,
            check=False,
        )
        assert r3.returncode == 0, r3.stderr

        calls = log_file.read_text(encoding="utf-8")
        assert "SEARCH:--tsv|download-best|/tmp/Napoleon (2004).mkv|en" in calls
        assert "SEARCH:--tsv|top10|/tmp/Napoleon (2004).mkv|en" in calls
        assert "SEARCH:--tsv|download-top10|/tmp/Napoleon (2004).mkv|en|1,2" in calls
        assert "SEARCH:--tsv|download-top10|/tmp/Napoleon (2004).mkv|pt-br" not in calls
        assert "NOTIFY:" in calls


def main() -> int:
    test_nemo_action_files()
    test_installer_idempotency_and_uninstall()
    test_helper_parsing_and_flows()
    print("Todos os testes da integracao Nemo passaram.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
