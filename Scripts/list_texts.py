# Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.
"""Compares the files in Plugins/HeyoteBBS/Languages with the texts in the source.

    python Scripts/list_texts.py          what each language lacks, or has too much
    python Scripts/list_texts.py new      all English texts, to start a language with
"""

import pathlib
import re
import sys

PLUGIN = pathlib.Path(__file__).resolve().parent.parent / "Plugins" / "HeyoteBBS"
PRIVATE = PLUGIN / "Source" / "HeyoteBBS" / "Private"
QUOTED = r'"((?:[^"\\]|\\.)*)"'
# Shown outside the screens, or put together from parts.
OTHERS = [
    "NEW MAIL", "NEW POSTS", "EVENT SOON", "ANNOUNCEMENT", "To all players: ", "Starting soon: ", "You have new mail.", "You picked up a tablet.",
    "Somebody is using it.", "A player has reported something.", "The board is closed. See the server's log.",
] + [a + b for a in ("Ban ", "Mute ") for b in ("for an hour", "for a day", "for a week", "for good")]


def english():
    source = (PRIVATE / "Core" / "BbsSession.cpp").read_text(encoding="utf-8")
    found = [m.group(1) for m in re.finditer(r"\b[TF]\(" + QUOTED, source)]
    # Tables whose texts are looked up where they are used.
    for table in re.findall(r"(?:const char\* (?:Names|Shown|Access|Kinds|Keys)\[\]|RightInfo kRights\[kRightCount\]) = \{(.*?)\};", source, re.S):
        found += re.findall(QUOTED, table)
    for file in ("BbsCore.h", "BbsText.cpp", "BbsSession.cpp"):
        for table in re.findall(r"Glow k?Glows\[[^\]]*\] = \{(.*?)\};", (PRIVATE / "Core" / file).read_text(encoding="utf-8"), re.S):
            found += re.findall(QUOTED, table)
    return list(dict.fromkeys(t for t in found + OTHERS if re.search("[A-Za-z]{2}", t)))


def main():
    texts = english()
    if sys.argv[1:] == ["new"]:
        print('"English" = ""')
        for text in texts:
            print(f'"{text}" = ""')
        return 0
    bad = 0
    for file in sorted((PLUGIN / "Languages").glob("*.txt")):
        has = dict(re.findall("^" + QUOTED + r"\s*=\s*" + QUOTED, file.read_text(encoding="utf-8"), re.M))
        has.pop("English", None)
        for text in texts:
            if not has.get(text):
                bad += 1
                print(f'{file.name} lacks "{text}"')
            # A tablet shows 38 characters, and a terminal 78.
            elif len(has[text]) > (38 if len(text) <= 38 else 78) and len(has[text]) > len(text):
                bad += 1
                print(f'{file.name} is too long ({len(has[text])}): "{has[text]}"')
        for text in has.keys() - set(texts):
            bad += 1
            print(f'{file.name} has "{text}", which is no longer used')
    print(f"{len(texts)} texts, {bad} to look at")
    return bad != 0


if __name__ == "__main__":
    sys.exit(main())
