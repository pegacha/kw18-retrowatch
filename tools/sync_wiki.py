"""Publish the KW18 notes from the Obsidian vault to the GitHub wiki.

The vault is the source of truth; the wiki is a read-only copy for people browsing the repo.

Usage (from the repo folder):
    python tools/sync_wiki.py                 # sync and push
    python tools/sync_wiki.py --no-push       # sync and commit only

The notes folder is given with --vault, or once in .vault-path (one line, not in git) so the
location of anyone's notes stays off GitHub.

Conversions applied to each note:
    - YAML frontmatter is removed (GitHub would render it as a table)
    - "KW18 Overview" becomes the wiki's Home page
    - Obsidian links [[Page|text]] become GitHub wiki links [[text|Page]]
    - file names use hyphens instead of spaces, as GitHub wiki expects

Pictures in the notes' attachments folder are copied to the wiki's attachments folder, so
notes link them with standard Markdown: ![text](attachments/name.svg).

The wiki is public. Nothing is written if a note holds a Bluetooth address, a path on
someone's computer or an email address that isn't listed below, if it holds any line of
.private-words (not in git: a phone's model, a town), or if an attachment isn't a picture.
"""
import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parent.parent
VAULT_PATH_FILE = PROJECT_ROOT / ".vault-path"
DEFAULT_WIKI_CHECKOUT = PROJECT_ROOT.parent / "kw18-retrowatch.wiki"
WIKI_REMOTE = "https://github.com/pegacha/kw18-retrowatch.wiki.git"

HOME_NOTE = "KW18 Overview"
ATTACHMENTS = "attachments"
GENERATED_FILES = {"_Sidebar.md", "_Footer.md"}

PRIVATE_WORDS_FILE = PROJECT_ROOT / ".private-words"
PICTURES = {".svg", ".png", ".jpg", ".webp"}
PRIVATE_PATTERNS = {
    "Bluetooth address": re.compile(r"\b(?:[0-9A-F]{2}[:-]){5}[0-9A-F]{2}\b", re.IGNORECASE),
    "path on a computer": re.compile(r"\b[A-Z]:[\\/]+Users\b|/mnt/[a-z]/|/home/\w|/Users/\w", re.IGNORECASE),
    "email address": re.compile(r"\b[\w.+-]+@[\w-]+\.[\w.-]+\b"),
}
# The stand-in for the watch's address, and companies' published contacts.
PUBLIC = {"AA:BB:CC:11:22:33", "service@adorone.com", "support@urbandroid.org"}

FRONTMATTER = re.compile(r"\A---\n.*?\n---\n", re.DOTALL)
OBSIDIAN_LINK = re.compile(r"\[\[([^\]|#]+)(?:#[^\]|]*)?(?:\|([^\]]+))?\]\]")


def wiki_page_name(note_name: str) -> str:
    return "Home" if note_name == HOME_NOTE else note_name


def wiki_file_name(note_name: str) -> str:
    return wiki_page_name(note_name).replace(" ", "-") + ".md"


def convert_link(match: re.Match) -> str:
    target = wiki_page_name(match.group(1).strip())
    text = match.group(2)
    if text:
        return f"[[{text}|{target}]]"
    if target == "Home":
        return f"[[{HOME_NOTE}|Home]]"
    return f"[[{target}]]"


def convert_note(markdown: str) -> str:
    without_frontmatter = FRONTMATTER.sub("", markdown.replace("\r\n", "\n"), count=1)
    return OBSIDIAN_LINK.sub(convert_link, without_frontmatter)


def build_sidebar(note_names: list[str]) -> str:
    lines = ["**KW18 RetroWatch**", "", f"- [[{HOME_NOTE}|Home]]"]
    for name in sorted(note_names):
        if name != HOME_NOTE:
            lines.append(f"- [[{name}]]")
    return "\n".join(lines) + "\n"


FOOTER = "_Published from the project's Obsidian notes by `tools/sync_wiki.py`. Edit the notes, not this page._\n"


def private_details(vault_folder: Path) -> list[str]:
    """What must not be published, as "note:line: what"."""
    words = PRIVATE_WORDS_FILE.read_text(encoding="utf-8").split("\n") if PRIVATE_WORDS_FILE.exists() else []
    patterns = dict(PRIVATE_PATTERNS)
    for word in filter(None, map(str.strip, words)):
        patterns[f'"{word}"'] = re.compile(rf"\b{re.escape(word)}\b", re.IGNORECASE)

    found = []
    for note in sorted(vault_folder.glob("*.md")):
        for number, line in enumerate(note.read_text(encoding="utf-8").splitlines(), start=1):
            for what, pattern in patterns.items():
                if any(match not in PUBLIC for match in pattern.findall(line)):
                    found.append(f"{note.name}:{number}: {what}")
    for attachment in (vault_folder / ATTACHMENTS).rglob("*"):
        if attachment.is_file() and attachment.suffix.lower() not in PICTURES:
            found.append(f"{attachment.name}: not a picture")
    return found


def run_git(checkout: Path, *args: str) -> str:
    result = subprocess.run(["git", "-C", str(checkout), *args], check=True, capture_output=True, text=True)
    return result.stdout


def ensure_checkout(checkout: Path) -> None:
    if (checkout / ".git").exists():
        run_git(checkout, "pull", "--ff-only")
    else:
        subprocess.run(["git", "clone", WIKI_REMOTE, str(checkout)], check=True)


def write_pages(vault_folder: Path, checkout: Path) -> None:
    notes = sorted(vault_folder.glob("*.md"))
    note_names = [note.stem for note in notes]

    wanted_files = {wiki_file_name(name) for name in note_names} | GENERATED_FILES
    for existing in checkout.glob("*.md"):
        if existing.name not in wanted_files:
            existing.unlink()

    for note in notes:
        page = convert_note(note.read_text(encoding="utf-8"))
        (checkout / wiki_file_name(note.stem)).write_text(page, encoding="utf-8", newline="\n")

    (checkout / "_Sidebar.md").write_text(build_sidebar(note_names), encoding="utf-8", newline="\n")
    (checkout / "_Footer.md").write_text(FOOTER, encoding="utf-8", newline="\n")


def copy_attachments(vault_folder: Path, checkout: Path) -> None:
    source = vault_folder / ATTACHMENTS
    target = checkout / ATTACHMENTS
    if target.exists():
        shutil.rmtree(target)
    if source.is_dir():
        shutil.copytree(source, target)


def commit_and_push(checkout: Path, push: bool) -> None:
    run_git(checkout, "add", "-A")
    if not run_git(checkout, "status", "--porcelain").strip():
        print("Wiki already up to date.")
        return
    run_git(checkout, "commit", "-m", "Sync from project notes")
    print("Committed wiki changes.")
    if push:
        run_git(checkout, "push")
        print("Pushed to GitHub.")


def saved_vault_folder() -> Path | None:
    if not VAULT_PATH_FILE.exists():
        return None
    return Path(VAULT_PATH_FILE.read_text(encoding="utf-8").strip())


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--vault", type=Path, default=saved_vault_folder(), help="folder with the KW18 notes")
    parser.add_argument("--wiki", type=Path, default=DEFAULT_WIKI_CHECKOUT, help="local clone of the wiki")
    parser.add_argument("--no-push", action="store_true", help="commit locally but don't push")
    args = parser.parse_args()
    if args.vault is None:
        parser.error(f"give --vault, or put the notes folder in {VAULT_PATH_FILE.name}")

    private = private_details(args.vault)
    if private:
        sys.exit("Not published. Take these out of the notes first:\n" + "\n".join(private))

    ensure_checkout(args.wiki)
    write_pages(args.vault, args.wiki)
    copy_attachments(args.vault, args.wiki)
    commit_and_push(args.wiki, push=not args.no_push)


if __name__ == "__main__":
    main()
