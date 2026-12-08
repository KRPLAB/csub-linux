#!/usr/bin/env python3
"""Helper grafico (Zenity + notify-send) para acoes do Nemo do Legendas Linux."""

from __future__ import annotations

import argparse
import contextlib
import html
import os
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Iterator, List, Optional, Tuple

LANG_LABELS = {
    "pt-br": "Português (Brasil)",
    "pt-pt": "Português (Portugal)",
    "pt-eu": "Português (Portugal)",
    "en": "Inglês",
}

NOT_FOUND_MESSAGE = "Nenhuma legenda compatível foi encontrada para este arquivo."


def find_search_binary() -> Optional[str]:
    env_bin = os.environ.get("LEGENDAS_SEARCH_BIN")
    if env_bin and os.access(env_bin, os.X_OK):
        return env_bin

    sibling = Path(__file__).resolve().parent / "legendas-search"
    if sibling.is_file() and os.access(sibling, os.X_OK):
        return str(sibling)

    found = shutil.which("legendas-search")
    if found:
        return found

    return None


def get_zenity_bin() -> Optional[str]:
    env_bin = os.environ.get("LEGENDAS_ZENITY_BIN")
    if env_bin:
        return env_bin
    return shutil.which("zenity")


def get_notify_bin() -> Optional[str]:
    env_bin = os.environ.get("LEGENDAS_NOTIFY_BIN")
    if env_bin:
        return env_bin
    return shutil.which("notify-send")


def parse_tsv_top10(stdout: str) -> List[Tuple[str, str, str, str]]:
    """Parseia saida `--tsv` de `legendas-search top10`: (index, id, date, name)."""
    entries: List[Tuple[str, str, str, str]] = []
    for raw_line in stdout.splitlines():
        line = raw_line.strip("\r\n")
        if not line:
            continue
        parts = line.split("\t", 3)
        if len(parts) < 4:
            continue
        idx, sub_id, sub_date, sub_name = parts
        if not idx.isdigit():
            continue
        entries.append((idx, sub_id, sub_date, sub_name))
    return entries


def parse_tsv_saved(stdout: str) -> List[str]:
    """Parseia saida `--tsv` de `download-best`/`download-top10`: linhas `SAVED\t<path>`."""
    saved: List[str] = []
    for raw_line in stdout.splitlines():
        line = raw_line.strip("\r\n")
        if line.startswith("SAVED\t"):
            path = line.split("\t", 1)[1]
            if path:
                saved.append(path)
    return saved


@contextlib.contextmanager
def progress_dialog(title: str, text: str) -> Iterator[None]:
    zenity = get_zenity_bin()
    if not zenity:
        yield
        return

    proc: Optional[subprocess.Popen[str]] = None
    try:
        proc = subprocess.Popen(
            [
                zenity,
                "--progress",
                "--pulsate",
                "--auto-close",
                "--no-cancel",
                "--title",
                title,
                "--text",
                html.escape(text),
                "--width=420",
            ],
            stdin=subprocess.PIPE,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            text=True,
        )
    except OSError:
        proc = None

    try:
        yield
    finally:
        if proc is not None:
            try:
                if proc.stdin is not None:
                    proc.stdin.write("100\n")
                    proc.stdin.flush()
                    proc.stdin.close()
                proc.wait(timeout=2.0)
            except Exception:
                proc.kill()
                proc.wait()


def notify_user(title: str, body: str, urgency: str = "normal") -> bool:
    notify = get_notify_bin()
    if not notify:
        return False
    try:
        res = subprocess.run(
            [
                notify,
                "-a",
                "Legendas",
                "-i",
                "media-view-subtitles",
                "-u",
                urgency,
                title,
                body,
            ],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            check=False,
        )
        return res.returncode == 0
    except OSError:
        return False


def show_info(title: str, message: str) -> None:
    zenity = get_zenity_bin()
    if zenity:
        subprocess.run(
            [
                zenity,
                "--info",
                "--title",
                title,
                "--text",
                html.escape(message),
                "--width=440",
            ],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            check=False,
        )
    else:
        print(f"{title}: {message}")


def show_error(title: str, message: str) -> None:
    zenity = get_zenity_bin()
    if zenity:
        subprocess.run(
            [
                zenity,
                "--error",
                "--title",
                title,
                "--text",
                html.escape(message),
                "--width=460",
            ],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            check=False,
        )
    else:
        print(f"{title}: {message}", file=sys.stderr)


def run_cli(binary: str, args: List[str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [binary, *args],
        capture_output=True,
        text=True,
        check=False,
    )


def run_best_mode(binary: str, lang: str, videos: List[str]) -> int:
    lang_label = LANG_LABELS.get(lang.lower(), lang)
    title = f"Legendas — {lang_label}"

    saved_all: List[str] = []
    not_found: List[str] = []
    errors: List[str] = []

    if len(videos) == 1:
        progress_text = f"Buscando e baixando a melhor legenda ({lang_label}) para:\n{Path(videos[0]).name}"
    else:
        progress_text = f"Buscando e baixando melhores legendas ({lang_label}) para {len(videos)} vídeos..."

    with progress_dialog(title, progress_text):
        for video in videos:
            proc = run_cli(binary, ["--tsv", "download-best", video, lang])
            video_name = Path(video).name
            if proc.returncode == 0:
                saved = parse_tsv_saved(proc.stdout)
                if saved:
                    saved_all.extend(saved)
                else:
                    not_found.append(video_name)
            elif proc.returncode == 3:
                not_found.append(video_name)
            else:
                detail = (proc.stderr or proc.stdout).strip() or f"código de saída {proc.returncode}"
                errors.append(f"{video_name}: {detail}")

    if saved_all and not errors and not not_found:
        if len(saved_all) == 1:
            body = f"Legenda salva:\n{Path(saved_all[0]).name}"
        else:
            body = f"{len(saved_all)} legendas salvas com sucesso."
        if not notify_user(title, body):
            show_info(title, body)
        return 0

    if not saved_all and not errors and not_found:
        if len(videos) == 1:
            show_info(title, NOT_FOUND_MESSAGE)
        else:
            show_info(title, f"Nenhuma legenda compatível encontrada para os {len(not_found)} vídeos selecionados.")
        return 0

    lines: List[str] = []
    if saved_all:
        lines.append(f"Baixadas ({len(saved_all)}):")
        for path in saved_all[:10]:
            lines.append(f"  • {Path(path).name}")
    if not_found:
        lines.append(f"Sem legenda compatível ({len(not_found)}):")
        for name in not_found[:10]:
            lines.append(f"  • {name}")
    if errors:
        lines.append(f"Erros ({len(errors)}):")
        for err in errors[:5]:
            lines.append(f"  • {err}")

    summary = "\n".join(lines)
    if errors:
        show_error(title, summary)
        return 1

    if not notify_user(title, summary):
        show_info(title, summary)
    return 0


def prompt_top10_selection(
    title: str,
    video_name: str,
    entries: List[Tuple[str, str, str, str]],
) -> Optional[str]:
    zenity = get_zenity_bin()
    if not zenity:
        return None

    cmd = [
        zenity,
        "--list",
        "--checklist",
        "--multiple",
        "--separator=,",
        "--print-column=2",
        "--title",
        title,
        "--text",
        html.escape(f"Selecione as legendas para baixar para:\n{video_name}"),
        "--width=780",
        "--height=420",
        "--column=Baixar",
        "--column=#",
        "--column=Legenda",
        "--column=Data",
    ]
    for pos, (idx, _sub_id, sub_date, sub_name) in enumerate(entries):
        cmd.extend(["TRUE" if pos == 0 else "FALSE", idx, sub_name, sub_date])

    res = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if res.returncode != 0:
        return None
    return res.stdout.strip()


def run_top10_mode(binary: str, lang: str, videos: List[str]) -> int:
    lang_label = LANG_LABELS.get(lang.lower(), lang)
    title = f"Legendas — Top 10 ({lang_label})"

    if len(videos) != 1:
        show_info(title, "Por favor, selecione apenas um arquivo para esta opção.")
        return 2

    video = videos[0]
    video_name = Path(video).name

    with progress_dialog(title, f"Buscando Top 10 legendas ({lang_label}) para:\n{video_name}"):
        search_proc = run_cli(binary, ["--tsv", "top10", video, lang])

    if search_proc.returncode == 3:
        show_info(title, NOT_FOUND_MESSAGE)
        return 0

    if search_proc.returncode != 0:
        detail = (search_proc.stderr or search_proc.stdout).strip() or "Não foi possível obter a lista de legendas."
        show_error(title, detail)
        return 1

    entries = parse_tsv_top10(search_proc.stdout)
    if not entries:
        show_info(title, NOT_FOUND_MESSAGE)
        return 0

    selection = prompt_top10_selection(title, video_name, entries)
    if selection is None:
        return 0

    if not selection:
        show_info(title, "Nenhuma legenda foi marcada para download.")
        return 0

    with progress_dialog(title, f"Baixando legenda(s) selecionada(s) para:\n{video_name}"):
        dl_proc = run_cli(binary, ["--tsv", "download-top10", video, lang, selection])

    if dl_proc.returncode != 0:
        detail = (dl_proc.stderr or dl_proc.stdout).strip() or "Não foi possível baixar as legendas."
        show_error(title, detail)
        return 1

    saved = parse_tsv_saved(dl_proc.stdout)
    if not saved:
        show_error(title, "O download terminou sem salvar arquivos de legenda.")
        return 1

    if len(saved) == 1:
        body = f"Legenda salva:\n{Path(saved[0]).name}"
    else:
        names = "\n".join(f"• {Path(p).name}" for p in saved[:10])
        body = f"{len(saved)} legendas salvas:\n{names}"

    if not notify_user(title, body):
        show_info(title, body)
    return 0


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Helper grafico do Nemo para o cliente Legendas Linux.")
    parser.add_argument("--mode", choices=("best", "top10"), required=True)
    parser.add_argument("--lang", required=True)
    parser.add_argument("videos", nargs="+")
    args = parser.parse_args(argv)

    binary = find_search_binary()
    if not binary:
        show_error(
            "Legendas",
            "Executável 'legendas-search' não encontrado.\n"
            "Execute install-nemo.py após compilar o projeto.",
        )
        return 1

    if args.mode == "best":
        return run_best_mode(binary, args.lang, args.videos)
    return run_top10_mode(binary, args.lang, args.videos)


if __name__ == "__main__":
    sys.exit(main())
