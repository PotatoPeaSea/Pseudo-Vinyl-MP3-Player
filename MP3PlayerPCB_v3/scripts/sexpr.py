"""Minimal KiCad s-expression reader/writer shared by the generator scripts."""


class Q(str):
    """A quoted string atom (bare atoms are plain str)."""


def parse(text):
    pos = 0
    n = len(text)
    stack = [[]]
    while pos < n:
        ch = text[pos]
        if ch in " \t\r\n":
            pos += 1
        elif ch == "(":
            new = []
            stack[-1].append(new)
            stack.append(new)
            pos += 1
        elif ch == ")":
            stack.pop()
            pos += 1
        elif ch == '"':
            pos += 1
            out = []
            while text[pos] != '"':
                if text[pos] == "\\":
                    pos += 1
                    out.append({"n": "\n", "t": "\t"}.get(text[pos], text[pos]))
                else:
                    out.append(text[pos])
                pos += 1
            pos += 1
            stack[-1].append(Q("".join(out)))
        else:
            start = pos
            while pos < n and text[pos] not in ' \t\r\n()"':
                pos += 1
            stack[-1].append(text[start:pos])
    return stack[0][0]


def _atom(a):
    if isinstance(a, Q):
        return '"' + a.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'
    if isinstance(a, float):
        s = ("%.4f" % a).rstrip("0").rstrip(".")
        return "0" if s in ("-0", "") else s
    return str(a)


def dump(node, indent=0):
    if not isinstance(node, list):
        return _atom(node)
    flat = "(" + " ".join(dump(c) for c in node) + ")"
    if len(flat) <= 110 or all(not isinstance(c, list) for c in node):
        return flat
    pad = "\t" * (indent + 1)
    parts = ["(" + _atom(node[0])]
    i = 1
    while i < len(node) and not isinstance(node[i], list):
        parts[0] += " " + _atom(node[i])
        i += 1
    for c in node[i:]:
        parts.append(pad + dump(c, indent + 1))
    return "\n".join(parts) + "\n" + "\t" * indent + ")"


def find(node, key):
    for c in node[1:]:
        if isinstance(c, list) and c and c[0] == key:
            return c
    return None


def findall(node, key):
    return [c for c in node[1:] if isinstance(c, list) and c and c[0] == key]
