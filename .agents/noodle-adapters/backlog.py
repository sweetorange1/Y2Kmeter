#!/usr/bin/env python3
"""Windows/UTF-8 safe backlog adapter for Noodle (todos.md)."""

from __future__ import annotations

import json
import os
import re
import sys
from pathlib import Path

ITEM_RE = re.compile(r"^(\d+)\.\s+\[([ xX])\]\s+(.*)$")
NEXT_ID_RE = re.compile(r"next-id:\s*(\d+)")
TAG_RE = re.compile(r"#([A-Za-z0-9_-]+)")
ESTIMATE_RE = re.compile(r"~(small|medium|large)\b")
PLAN_RE = re.compile(r"\[\[plans/(\d+-[^/\]]+)/overview\]\]")


def todos_path() -> Path:
    return Path(os.environ.get("NOODLE_TODOS_FILE", "todos.md"))


def cmd_sync() -> int:
    path = todos_path()
    if not path.is_file():
        return 0
    section = ""
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("## "):
            section = line[3:].strip()
            continue
        m = ITEM_RE.match(line)
        if not m:
            continue
        item_id, mark, raw = m.group(1), m.group(2), m.group(3)
        status = "done" if mark.lower() == "x" else "open"
        tags = TAG_RE.findall(raw)
        est_m = ESTIMATE_RE.search(raw)
        plan_m = PLAN_RE.search(raw)

        title = TAG_RE.sub("", raw)
        title = ESTIMATE_RE.sub("", title)
        title = re.sub(r"\[\[plans/[^\]]+\]\]", "", title)
        title = re.sub(r"\s+", " ", title).strip()

        record: dict[str, object] = {
            "id": item_id,
            "title": title,
            "status": status,
        }
        if section:
            record["section"] = section
        if tags:
            record["tags"] = tags
        if est_m:
            record["estimate"] = est_m.group(1)
        if plan_m:
            record["plan"] = f"brain/plans/{plan_m.group(1)}/overview.md"
        print(json.dumps(record, ensure_ascii=False))
    return 0


def cmd_add() -> int:
    payload = json.loads(sys.stdin.read() or "{}")
    title = str(payload.get("title", "")).strip()
    section = str(payload.get("section", "")).strip() or "Inbox"
    if not title:
        print("title required", file=sys.stderr)
        return 1

    path = todos_path()
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.is_file():
        path.write_text("# Todos\n\n<!-- next-id: 1 -->\n\n## Inbox\n", encoding="utf-8")

    content = path.read_text(encoding="utf-8")
    next_m = NEXT_ID_RE.search(content)
    if next_m:
        next_id = int(next_m.group(1))
    else:
        ids = [int(m.group(1)) for line in content.splitlines() if (m := ITEM_RE.match(line))]
        next_id = (max(ids) if ids else 0) + 1

    lines = content.splitlines()
    heading = f"## {section}"
    if heading not in [ln.strip() for ln in lines]:
        lines.extend(["", heading])
    lines.append(f"{next_id}. [ ] {title}")

    updated = "\n".join(lines) + "\n"
    if NEXT_ID_RE.search(updated):
        updated = NEXT_ID_RE.sub(f"next-id: {next_id + 1}", updated, count=1)
    else:
        updated = updated.replace("# Todos\n", f"# Todos\n\n<!-- next-id: {next_id + 1} -->\n", 1)

    path.write_text(updated, encoding="utf-8", newline="\n")
    print(next_id)
    return 0


def cmd_done(args: list[str]) -> int:
    if not args or not args[0].strip():
        print("id required", file=sys.stderr)
        return 1
    item_id = args[0].strip()
    path = todos_path()
    if not path.is_file():
        print("todos file not found", file=sys.stderr)
        return 1

    pattern = re.compile(rf"^{re.escape(item_id)}\.\s+\[ \]")
    lines = [pattern.sub(f"{item_id}. [x]", ln, count=1) for ln in path.read_text(encoding="utf-8").splitlines()]
    path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    return 0


def cmd_edit(args: list[str]) -> int:
    if not args or not args[0].strip():
        print("id required", file=sys.stderr)
        return 1
    item_id = args[0].strip()
    payload = json.loads(sys.stdin.read() or "{}")
    title = str(payload.get("title", "")).strip()
    if not title:
        print("title required", file=sys.stderr)
        return 1
    path = todos_path()
    if not path.is_file():
        print("todos file not found", file=sys.stderr)
        return 1

    pattern = re.compile(rf"^({re.escape(item_id)}\.\s+\[[ xX]\]\s+).*$")
    lines = [pattern.sub(rf"\g<1>{title}", ln, count=1) for ln in path.read_text(encoding="utf-8").splitlines()]
    path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    return 0


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: backlog.py <sync|add|done|edit> [args...]", file=sys.stderr)
        return 2
    action = sys.argv[1]
    if action == "sync":
        return cmd_sync()
    if action == "add":
        return cmd_add()
    if action == "done":
        return cmd_done(sys.argv[2:])
    if action == "edit":
        return cmd_edit(sys.argv[2:])
    print(f"unknown action: {action}", file=sys.stderr)
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
