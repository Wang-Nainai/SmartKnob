"""Extract text literals from the project's UI and motor sources."""
import re


# Tokenize quoted text before skipping comments so URLs and escaped quotes survive.
_TOKEN = re.compile(r'''//[^\n]*|/\*.*?\*/|'(?:[^'\\]|\\.)*'|"((?:[^"\\]|\\.)*)"''', re.S)
_HEX = re.compile(rb"\\x([0-9a-fA-F]{2})")


def ui_strings(source):
    for token in _TOKEN.finditer(source):
        raw = token.group(1)
        if raw is not None:
            data = _HEX.sub(lambda m: bytes([int(m[1], 16)]), raw.encode("utf-8"))
            yield data.decode("utf-8", errors="replace")
