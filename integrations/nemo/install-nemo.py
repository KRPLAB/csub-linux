#!/usr/bin/env python3
"""Instalador/desinstalador idempotente das acoes e submenus do Nemo (Nemo 6.x)."""

from __future__ import annotations

import argparse
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent.parent
ACTIONS_SRC_DIR = SCRIPT_DIR / "actions"
ASSETS_SRC_DIR = REPO_ROOT / "assets"
HELPER_SRC = SCRIPT_DIR / "legendas-nemo.py"
FALLBACK_SUBMENU_ICON = "media-view-subtitles"


def find_default_binary() -> Path:
    candidates = [
        REPO_ROOT / "build" / "legendas-search",
        REPO_ROOT.parent / "build" / "legendas-search",
        REPO_ROOT.parent / "build" / "linux-client" / "legendas-search",
    ]
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    return candidates[0]


DEFAULT_BINARY = find_default_binary()

SUBMENU_SPEC: List[Tuple[str, str, str, List[Tuple[str, str]]]] = [
    (
        "Baixar legendas em português (Brasil)",
        "pt-br.svg",
        "csub-flag-pt-br",
        [
            ("legendas-ptbr-best.nemo_action", "Melhor legenda"),
            ("legendas-ptbr-top10.nemo_action", "Top 10"),
        ],
    ),
    (
        "Baixar legendas em português (Portugal)",
        "pt-pt.svg",
        "csub-flag-pt-pt",
        [
            ("legendas-ptpt-best.nemo_action", "Melhor legenda"),
            ("legendas-ptpt-top10.nemo_action", "Top 10"),
        ],
    ),
    (
        "Baixar legendas em inglês",
        "eng.svg",
        "csub-flag-en",
        [
            ("legendas-en-best.nemo_action", "Melhor legenda"),
            ("legendas-en-top10.nemo_action", "Top 10"),
        ],
    ),
]

MANAGED_SUBMENU_UUIDS = {label for label, _, _, _ in SUBMENU_SPEC}
MANAGED_ACTION_FILES = [
    action_uuid for _, _, _, children in SUBMENU_SPEC for action_uuid, _ in children
]
MANAGED_ACTION_SET = set(MANAGED_ACTION_FILES)


def refresh_hicolor_icon_cache(hicolor_dir: Path) -> None:
    if not (hicolor_dir / "index.theme").exists():
        return
    updater = shutil.which("gtk-update-icon-cache")
    if updater is None:
        return
    subprocess.run(
        [updater, "-f", "-t", "-q", str(hicolor_dir)],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        check=False,
    )


def resolve_submenu_icon(icon_name: str, installed_icons: set[str]) -> str:
    if icon_name in installed_icons:
        return icon_name
    return FALLBACK_SUBMENU_ICON


def build_managed_submenus(installed_icons: Optional[set[str]] = None) -> List[Dict[str, Any]]:
    available = installed_icons or set()
    submenus: List[Dict[str, Any]] = []
    for submenu_label, _, icon_name, children in SUBMENU_SPEC:
        submenus.append(
            {
                "uuid": submenu_label,
                "type": "submenu",
                "user-label": submenu_label,
                "user-icon": resolve_submenu_icon(icon_name, available),
                "accelerator": None,
                "children": [
                    {
                        "uuid": action_uuid,
                        "type": "action",
                        "user-label": item_label,
                        "user-icon": None,
                        "accelerator": None,
                    }
                    for action_uuid, item_label in children
                ],
            }
        )
    return submenus


def strip_managed_nodes(nodes: List[Dict[str, Any]]) -> List[Dict[str, Any]]:
    cleaned: List[Dict[str, Any]] = []
    for node in nodes:
        if not isinstance(node, dict):
            continue
        node_type = node.get("type")
        node_uuid = node.get("uuid")

        if node_type == "submenu" and node_uuid in MANAGED_SUBMENU_UUIDS:
            continue
        if node_type == "action" and node_uuid in MANAGED_ACTION_SET:
            continue

        copied = dict(node)
        if node_type == "submenu" and isinstance(node.get("children"), list):
            copied["children"] = strip_managed_nodes(node["children"])
        cleaned.append(copied)
    return cleaned


def load_actions_tree(tree_path: Path) -> Dict[str, Any]:
    if not tree_path.exists():
        return {"toplevel": []}

    with tree_path.open("r", encoding="utf-8") as fh:
        data = json.load(fh)

    if not isinstance(data, dict) or not isinstance(data.get("toplevel"), list):
        raise ValueError(f"Formato inesperado em '{tree_path}': esperado objeto JSON com lista 'toplevel'.")
    return data


def atomic_write_json(path: Path, data: Dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists():
        backup = path.with_suffix(path.suffix + ".bak")
        shutil.copy2(path, backup)

    fd, tmp_name = tempfile.mkstemp(prefix=".actions-tree-", suffix=".tmp", dir=str(path.parent))
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as fh:
            json.dump(data, fh, indent=2, ensure_ascii=False)
            fh.write("\n")
        os.replace(tmp_name, path)
    except Exception:
        with open(os.devnull, "w", encoding="utf-8"):
            pass
        if os.path.exists(tmp_name):
            os.unlink(tmp_name)
        raise


def copy_executable(src: Path, dst: Path) -> None:
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)
    mode = dst.stat().st_mode
    dst.chmod(mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


def install(data_dir: Path, config_dir: Path, binary_path: Path, update_tree: bool) -> int:
    if not binary_path.is_file() or not os.access(binary_path, os.X_OK):
        print(
            f"Erro: binario '{binary_path}' nao encontrado ou sem permissao de execucao.\n"
            "Compile antes com: cmake -S . -B build && cmake --build build",
            file=sys.stderr,
        )
        return 1

    actions_dir = data_dir / "nemo" / "actions"
    helper_dir = actions_dir / "legendas-nemo"
    hicolor_dir = data_dir / "icons" / "hicolor"
    icons_dir = hicolor_dir / "scalable" / "apps"
    actions_dir.mkdir(parents=True, exist_ok=True)
    helper_dir.mkdir(parents=True, exist_ok=True)

    copy_executable(binary_path, helper_dir / "legendas-search")
    copy_executable(HELPER_SRC, helper_dir / "legendas-nemo.py")

    installed_icons: set[str] = set()
    for _, src_filename, icon_name, _ in SUBMENU_SPEC:
        src_icon = ASSETS_SRC_DIR / src_filename
        if src_icon.is_file():
            icons_dir.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src_icon, icons_dir / f"{icon_name}.svg")
            installed_icons.add(icon_name)

    if installed_icons:
        refresh_hicolor_icon_cache(hicolor_dir)

    for filename in MANAGED_ACTION_FILES:
        src = ACTIONS_SRC_DIR / filename
        if not src.is_file():
            print(f"Erro: arquivo de acao ausente: {src}", file=sys.stderr)
            return 1
        shutil.copy2(src, actions_dir / filename)

    print(f"Instalado em: {actions_dir}")
    print(f"  - Binario e helper em: {helper_dir}")
    print(f"  - {len(MANAGED_ACTION_FILES)} arquivos .nemo_action copiados")
    if installed_icons:
        print(f"  - {len(installed_icons)} icones de bandeira instalados no tema hicolor: {icons_dir}")

    if update_tree:
        tree_path = config_dir / "nemo" / "actions-tree.json"
        data = load_actions_tree(tree_path)
        data["toplevel"] = strip_managed_nodes(data["toplevel"]) + build_managed_submenus(installed_icons)
        atomic_write_json(tree_path, data)
        print(f"  - Submenus configurados em: {tree_path}")

    print("\nSe o Nemo estiver aberto e os submenus nao aparecerem imediatamente, reinicie-o com:")
    print("  nemo --quit && nemo &")
    return 0


def uninstall(data_dir: Path, config_dir: Path, update_tree: bool) -> int:
    actions_dir = data_dir / "nemo" / "actions"
    helper_dir = actions_dir / "legendas-nemo"

    removed_actions = 0
    for filename in MANAGED_ACTION_FILES:
        target = actions_dir / filename
        if target.exists():
            target.unlink()
            removed_actions += 1

    if helper_dir.exists():
        shutil.rmtree(helper_dir)

    hicolor_dir = data_dir / "icons" / "hicolor"
    icons_dir = hicolor_dir / "scalable" / "apps"
    removed_icons = 0
    for _, _, icon_name, _ in SUBMENU_SPEC:
        icon_file = icons_dir / f"{icon_name}.svg"
        if icon_file.exists():
            icon_file.unlink()
            removed_icons += 1
    if removed_icons:
        refresh_hicolor_icon_cache(hicolor_dir)

    print(
        f"Removidos {removed_actions} arquivos .nemo_action, "
        f"{removed_icons} icones e pasta auxiliar (se existente)."
    )

    if update_tree:
        tree_path = config_dir / "nemo" / "actions-tree.json"
        if tree_path.exists():
            data = load_actions_tree(tree_path)
            data["toplevel"] = strip_managed_nodes(data["toplevel"])
            atomic_write_json(tree_path, data)
            print(f"Submenus removidos de: {tree_path}")

    return 0


def resolve_xdg_dirs() -> Tuple[Path, Path]:
    data_home = Path(os.environ.get("XDG_DATA_HOME") or (Path.home() / ".local" / "share"))
    config_home = Path(os.environ.get("XDG_CONFIG_HOME") or (Path.home() / ".config"))
    return data_home, config_home


def main(argv: Optional[List[str]] = None) -> int:
    default_data, default_config = resolve_xdg_dirs()
    parser = argparse.ArgumentParser(
        description="Instala ou remove as acoes de legenda no menu de contexto do Nemo."
    )
    parser.add_argument("--uninstall", action="store_true", help="Remove as acoes e submenus instalados.")
    parser.add_argument("--binary", type=Path, default=DEFAULT_BINARY, help="Caminho para o binario legendas-search.")
    parser.add_argument("--data-dir", type=Path, default=default_data, help="Diretorio XDG_DATA_HOME.")
    parser.add_argument("--config-dir", type=Path, default=default_config, help="Diretorio XDG_CONFIG_HOME.")
    parser.add_argument(
        "--no-submenus",
        action="store_true",
        help="Nao altera actions-tree.json (instala apenas os .nemo_action).",
    )
    args = parser.parse_args(argv)

    if args.uninstall:
        return uninstall(args.data_dir, args.config_dir, update_tree=not args.no_submenus)
    return install(args.data_dir, args.config_dir, args.binary, update_tree=not args.no_submenus)


if __name__ == "__main__":
    sys.exit(main())
