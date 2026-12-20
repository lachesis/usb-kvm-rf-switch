#!/usr/bin/env python3
"""Export actual user messages from an OpenCode session database.

Only session_message rows of type ``user`` and answers recorded by the
``question`` tool are included. Assistant messages, tool outputs, compaction
records, and background notifications are deliberately excluded.
"""

import argparse
import json
import os
from pathlib import Path
import sqlite3


def text_from_message(data):
    obj = json.loads(data)
    text = obj.get("text")
    if isinstance(text, str) and text.strip():
        return text
    content = obj.get("content")
    if isinstance(content, str):
        return content
    if isinstance(content, list):
        return "\n".join(
            part.get("text", "")
            for part in content
            if isinstance(part, dict) and part.get("type") == "text"
        )
    return ""


def flatten_answers(value):
    if isinstance(value, str):
        yield value
    elif isinstance(value, list):
        for item in value:
            yield from flatten_answers(item)
    elif isinstance(value, dict):
        for key in ("text", "answer", "label"):
            if isinstance(value.get(key), str):
                yield value[key]
                return


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--database",
        type=Path,
        default=Path.home() / ".local/share/opencode/opencode.db",
    )
    parser.add_argument("--session-id", default=os.environ.get("OPENCODE_SESSION_ID"))
    parser.add_argument("--output", type=Path, default=Path("user-messages.txt"))
    args = parser.parse_args()
    if not args.session_id:
        parser.error("--session-id or OPENCODE_SESSION_ID is required")

    connection = sqlite3.connect(args.database)
    messages = []
    for seq, data in connection.execute(
        "SELECT seq, data FROM session_message WHERE session_id = ? AND type = 'user' ORDER BY seq",
        (args.session_id,),
    ):
        obj = json.loads(data)
        created = obj.get("time", {}).get("created", seq)
        text = text_from_message(data).strip()
        if text:
            messages.append((created, 0, seq, 0, 0, text))

    for ordinal, data in connection.execute(
        """
        SELECT ordinal, data FROM session_part
        WHERE session_id = ? AND type = 'tool'
          AND json_extract(data, '$.name') = 'question'
        ORDER BY rowid
        """,
        (args.session_id,),
    ):
        obj = json.loads(data)
        metadata = obj.get("state", {}).get("metadata", {})
        answers = metadata.get("answers", [])
        timestamp = obj.get("time", {}).get("completed") or obj.get("time", {}).get("created", 0)
        for answer_index, answer in enumerate(flatten_answers(answers)):
            answer = answer.strip()
            if answer:
                messages.append((timestamp, 1, 0, ordinal, answer_index, answer))

    messages.sort(key=lambda item: item[:5])
    args.output.write_text("\n\n\n\n".join(item[5] for item in messages) + "\n")
    print(f"Wrote {len(messages)} messages to {args.output}")


if __name__ == "__main__":
    main()
