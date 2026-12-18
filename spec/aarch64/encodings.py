"""Extracts the encoding tree of the A64 instruction set from the Arm ISA XML.

The tree follows the decode hierarchy of encodingindex.xml down to the
encoding classes, and lists the encodings of each class from its table, with
the ASL function that executes each encoding. Every node and encoding has an
absolute condition: a pattern of 32 bits, most significant first, and the
patterns a word must not match. docs/Encodings.md describes the format.

    python3 encodings.py ISA_XML_DIR OUTPUT.json [--asl ALL_INSTRUCTIONS.asl]

With --asl, every function is checked against the functions the extracted
ASL defines, and each encoding lists the features whose absence its decode
makes undefined. The extraction fails on any construct it does not understand,
and on siblings that overlap, leave a gap, or lie outside their parent.
"""

import argparse
import json
import os
import re
import sys
import xml.etree.ElementTree as ET


class ExtractError(Exception):
    pass


class Condition:
    """A pattern of 32 characters among 0, 1, and x, with excluded patterns.

    `shouldbe` marks the bits that a should-be bit of an instruction file
    fixes, which the coverage check treats as free.
    """

    def __init__(self, pattern="x" * 32, exclude=(), shouldbe="x" * 32):
        self.pattern = pattern
        self.exclude = list(exclude)
        self.shouldbe = shouldbe

    def conjoin(self, other):
        """Returns the conjunction with another condition, or None when the
        patterns disagree on a fixed bit."""
        pattern = merge(self.pattern, other.pattern)
        if pattern is None:
            return None
        shouldbe = merge(self.shouldbe, other.shouldbe) or self.shouldbe
        result = Condition(pattern, [], shouldbe)
        for e in self.exclude + other.exclude:
            if merge(pattern, e) is not None:
                result.add_exclusion(e)
        return result

    def add_exclusion(self, pattern):
        """Adds an excluded pattern unless another covers it, and drops the
        patterns it covers."""
        if any(contains(e, pattern) for e in self.exclude):
            return
        self.exclude = [e for e in self.exclude if not contains(pattern, e)]
        self.exclude.append(pattern)

    def loose_pattern(self):
        """Returns the pattern with its should-be bits free."""
        return "".join("x" if s != "x" else p for p, s in zip(self.pattern, self.shouldbe))

    def to_json(self):
        return {"pattern": self.pattern, "exclude": self.exclude}


def merge(a, b):
    """Returns the pattern that fixes the bits either pattern fixes, or None
    when they disagree."""
    out = []
    for x, y in zip(a, b):
        if x == "x":
            out.append(y)
        elif y == "x" or x == y:
            out.append(x)
        else:
            return None
    return "".join(out)


def contains(general, specific):
    """Returns whether every word that matches `specific` matches `general`."""
    return all(g == "x" or g == s for g, s in zip(general, specific))


def field_pattern(hibit, value):
    """Returns the pattern that fixes the bits of a field to a value."""
    bits = ["x"] * 32
    for i, c in enumerate(value):
        bits[31 - (hibit - i)] = c
    return "".join(bits)


def field_condition(hibit, width, text, where):
    """Returns the condition of a field value: a pattern, an exclusion, or
    none for an empty value."""
    text = text.strip()
    if not text:
        return Condition()
    negated = text.startswith("!=")
    value = text[2:].strip() if negated else text
    if len(value) != width or not re.fullmatch(r"[01x]+", value):
        raise ExtractError(f"{where}: unsupported field value {text!r}")
    pattern = field_pattern(hibit, value)
    return Condition(exclude=[pattern]) if negated else Condition(pattern)


def box_condition(box, where):
    """Returns the condition a box of a diagram or a decode element imposes."""
    hibit = int(box.get("hibit"))
    cells = box.findall("./c")
    if len(cells) == 1 and (cells[0].text or "").strip().startswith("!="):
        width = int(box.get("width") or cells[0].get("colspan") or "1")
        return field_condition(hibit, width, cells[0].text, where)
    value, shouldbe = "", ""
    for c in cells:
        text = (c.text or "").strip()
        span = int(c.get("colspan") or "1")
        if text in ("", "x"):
            value += "x" * span
            shouldbe += "x" * span
        elif text in ("(0)", "(1)"):
            value += text[1]
            shouldbe += text[1]
        elif re.fullmatch(r"[01x]+", text) and len(text) == span:
            value += text
            shouldbe += "x" * span
        else:
            raise ExtractError(f"{where}: unsupported cell {text!r}")
    width = int(box.get("width") or len(value))
    if len(value) != width:
        raise ExtractError(f"{where}: box of width {width} has {len(value)} bits")
    return Condition(field_pattern(hibit, value), [], field_pattern(hibit, shouldbe))


def diagram_fields(regdiagram):
    """Returns the position and width of each named field of a diagram."""
    fields = {}
    for box in regdiagram.findall("./box"):
        name = box.get("name")
        if not name:
            continue
        width = int(box.get("width") or "0") or sum(
            int(c.get("colspan") or "1") for c in box.findall("./c")
        )
        fields[name] = (int(box.get("hibit")), width)
    return fields


def expression_condition(text, fields, where):
    """Returns the condition of a constraint written as terms joined by `&&`,
    each `f == v`, `f != v`, or `!(f == a && g IN {b, c} && ...)`, with the
    values quoted or not. A negated conjunction excludes one pattern for each
    combination of the values of its terms."""
    value = r"'?(\(?[01x]+\)?)'?"

    def fixed(terms):
        pattern = "x" * 32
        for name, v in terms:
            v = v.strip("()")
            if name not in fields or fields[name][1] != len(v):
                raise ExtractError(f"{where}: unknown field {name} in {text!r}")
            pattern = merge(pattern, field_pattern(fields[name][0], v))
            if pattern is None:
                raise ExtractError(f"{where}: contradictory constraint {text!r}")
        return pattern

    m = re.fullmatch(r"\s*!\((.*)\)\s*", text)
    if m:
        choices = [[]]
        for term in m.group(1).split("&&"):
            t = re.fullmatch(r"\s*(\w+)\s*==\s*" + value + r"\s*", term)
            u = re.fullmatch(r"\s*(\w+)\s+IN\s+\{([^}]*)\}\s*", term)
            if t:
                values = [t.group(2)]
            elif u:
                values = [v.strip().strip("'") for v in u.group(2).split(",")]
            else:
                raise ExtractError(f"{where}: unsupported constraint {text!r}")
            name = (t or u).group(1)
            choices = [c + [(name, v)] for c in choices for v in values]
        return Condition(exclude=[fixed(c) for c in choices])
    condition = Condition()
    for term in text.split("&&"):
        t = re.fullmatch(r"\s*(\w+)\s*(==|!=)\s*" + value + r"\s*", term)
        if not t:
            raise ExtractError(f"{where}: unsupported constraint {text!r}")
        name, op, v = t.groups()
        pattern = fixed([(name, v)])
        if op == "!=":
            part = Condition(exclude=[pattern])
        elif v.startswith("("):
            part = Condition(pattern, [], pattern)
        else:
            part = Condition(pattern)
        condition = condition.conjoin(part)
        if condition is None:
            raise ExtractError(f"{where}: contradictory constraint {text!r}")
    return condition


# A condition of the decode section of a function under which the encoding
# is undefined.
UNDEF_CHECK = re.compile(
    r"\bif\s+((?:(?!\bthen\b).)*?)\s+then\s+EndOfDecode\(Decode_UNDEF\)", re.S
)
# A field of the instruction that the binary unpacking of a function binds.
UNPACK = re.compile(
    r"let\s+(\w+)\s*=\s*instruction\[\s*(\d+)\s*(?::\s*([\d\s()+-]+))?\]\s*;"
)
FEATURE = re.compile(r"IsFeatureImplemented\((FEAT_\w+)\)")
FIELD_TEST = re.compile(r"^\(?\s*(\w+)\s*(==|!=)\s*'([01x]+)'\s*\)?$")


def arithmetic(text):
    """Evaluates the sums and differences of constants of a bit range."""
    if not re.fullmatch(r"[\d\s()+-]+", text):
        raise ExtractError(f"unknown bit position {text!r}")
    return eval(text, {"__builtins__": {}})


def negated_features(text, where):
    """Returns the features of a condition of undefined behavior, each tested
    under a negation, either directly or around a parenthesized expression,
    so that its absence can make the condition true. A feature tested
    without a negation is an error."""
    negated = []
    for match in re.finditer(r"!\s*\(", text):
        depth = 0
        for end in range(match.end() - 1, len(text)):
            depth += text[end] == "("
            depth -= text[end] == ")"
            if depth == 0:
                break
        negated.append((match.start(), end))
    features = []
    for match in FEATURE.finditer(text):
        direct = re.search(r"!\s*$", text[: match.start()])
        if not direct and not any(a < match.start() < b for a, b in negated):
            raise ExtractError(f"{where}: {match.group(0)} without a negation")
        features.append(match.group(1))
    return features


def top_level(text, separator):
    """Splits an expression at the separators outside parentheses."""
    parts, depth, start = [], 0, 0
    for i, c in enumerate(text):
        depth += c == "("
        depth -= c == ")"
        if depth == 0 and text.startswith(separator, i):
            parts.append(text[start:i])
            start = i + len(separator)
    return [p.strip() for p in parts + [text[start:]]]


def fields_pattern(fields, names, value):
    """Returns the pattern of the words whose concatenation of fields matches
    a value, or nothing when the fields or the value are not understood."""
    value = value.replace(" ", "")
    if any(n not in fields for n in names):
        return None
    if sum(fields[n][1] for n in names) != len(value):
        return None
    pattern = list("x" * 32)
    for name in names:
        hibit, width = fields[name]
        pattern[31 - hibit : 31 - hibit + width] = value[:width]
        value = value[width:]
    return "".join(pattern)


def conjoin_patterns(a, b):
    """Returns the conjunction of two patterns, or nothing if they disagree."""
    if a is None or b is None:
        return None
    return merge(a, b)


def decode_checks(asl):
    """Returns, by function of the extracted ASL, the fields that its binary
    unpacking binds as (high bit, width) and each condition under which its
    decode section makes the encoding undefined, with the pattern of the
    words that reach the condition through the arms of case statements."""
    checks = {}
    for match in re.finditer(r"^func\s+(instr_\w+)\b(.*?)^end;", asl, re.S | re.M):
        body = match.group(2)
        fields = {}
        for name, high, low in UNPACK.findall(body):
            low = arithmetic(low) if low else int(high)
            fields[name] = (int(high), int(high) - low + 1)
        start = body.find("// beginning of decode section")
        end = body.find("// end of decode section")
        conditions = []
        if 0 <= start < end:
            section = body[start:end]
            # The pattern of the words that reach each line, from the arms of
            # the case statements around it.
            reach = []
            stack = []
            for line in section.split("\n"):
                text = line.strip()
                indent = len(line) - len(line.lstrip())
                if text:
                    while stack and stack[-1][0] == "arm" and stack[-1][1] >= indent:
                        stack.pop()
                    if text.startswith("end;") and stack and stack[-1][:2] == (
                        "case",
                        indent,
                    ):
                        stack.pop()
                    elif m := re.match(r"case\s+(.+?)\s+of$", text):
                        names = [n.strip() for n in m.group(1).split("::")]
                        stack.append(("case", indent, names))
                    elif m := re.match(r"when\s+'([01x ]+)'\s*=>", text):
                        names = stack[-1][2] if stack and stack[-1][0] == "case" else []
                        arm = fields_pattern(fields, names, m.group(1))
                        stack.append(("arm", indent, arm or "x" * 32))
                    elif text.startswith("when ") or text.startswith("otherwise"):
                        stack.append(("arm", indent, "x" * 32))
                pattern = "x" * 32
                for entry in stack:
                    if entry[0] == "arm":
                        pattern = conjoin_patterns(pattern, entry[2]) or pattern
                reach.append(pattern)
            for check in UNDEF_CHECK.finditer(section):
                line = section.count("\n", 0, check.start())
                conditions.append((check.group(1), reach[line]))
        checks[match.group(1)] = (fields, conditions)
    return checks


def undefined_without(checks, condition, where):
    """Returns the features whose absence makes the decode undefined for some
    word of a condition, each with the pattern of the words for which its
    check applies: those that reach the check and pass the tests of fields
    against values among its conjuncts."""
    fields, conditions = checks
    found = []
    for text, reach in conditions:
        pattern = reach
        for conjunct in top_level(" ".join(text.split()), "&&"):
            test = FIELD_TEST.match(conjunct)
            if test and test.group(2) == "==" and test.group(1) in fields:
                own = fields_pattern(fields, [test.group(1)], test.group(3))
                pattern = conjoin_patterns(pattern, own) if own else pattern
        if pattern is None:
            continue
        merged = condition.conjoin(Condition(pattern))
        if merged is None or any(
            contains(e, merged.pattern) for e in merged.exclude
        ):
            continue
        for feature in negated_features(text, where):
            entry = {"feature": feature, "pattern": pattern}
            if entry not in found:
                found.append(entry)
    return sorted(found, key=lambda e: (e["feature"], e["pattern"]))


class Extractor:
    def __init__(self, xml_dir, functions):
        self.xml_dir = xml_dir
        self.functions = functions
        self.files = {}
        index = ET.parse(os.path.join(xml_dir, "encodingindex.xml")).getroot()
        self.isa = index.get("instructionset")
        self.hierarchy = index.find("./hierarchy")
        self.sections = {s.get("id"): s for s in index.iter("iclass_sect")}

    def instruction_file(self, name):
        if name not in self.files:
            path = os.path.join(self.xml_dir, name)
            if not os.path.exists(path):
                raise ExtractError(f"missing instruction file {name}")
            self.files[name] = ET.parse(path).getroot()
        return self.files[name]

    def node(self, element, parent):
        where = element.get("groupname") or element.get("iclass")
        condition = parent
        for box in element.find("./decode").findall("./box"):
            condition = condition.conjoin(box_condition(box, where))
            if condition is None:
                raise ExtractError(f"{where}: unsatisfiable decode")
        if element.get("iclass"):
            return self.leaf(element, condition)
        children = [self.node(child, condition) for child in element.findall("./node")]
        return {"name": element.get("groupname"), "condition": condition, "children": children}

    def leaf(self, element, condition):
        iclass = element.get("iclass")
        if element.get("unallocated"):
            return {"iclass": iclass, "unallocated": True, "condition": condition}
        section = self.sections.get(iclass)
        if section is None:
            raise ExtractError(f"{iclass}: no encoding table")
        fields = diagram_fields(section.find("./regdiagram"))
        for dc in section.iter("decode_constraint"):
            condition = condition.conjoin(
                expression_condition(dc.get("name"), fields, iclass)
            )
        table = section.find("./instructiontable")
        names = [
            th.text.strip() for th in table.iter("th") if th.get("class") == "bitfields"
        ]
        encodings = []
        for row in table.iter("tr"):
            if not row.get("encname"):
                continue
            encodings.append(self.encoding(row, names, fields, condition, iclass))
        # A row whose pattern contains the pattern of another row it overlaps
        # is the default of the table for the words the other row leaves.
        for general in encodings:
            for specific in encodings:
                g, sp = general["condition"], specific["condition"]
                if specific is general or not contains(g.pattern, sp.pattern):
                    continue
                overlaps = []
                walk(sp.pattern, [(sp, False), (g, False)],
                     lambda cube, st: overlaps.append(st[0] and st[1]))
                if not any(overlaps):
                    continue
                if g.pattern == sp.pattern:
                    raise ExtractError(f"{general['name']} and {specific['name']} agree")
                if sp.exclude:
                    raise ExtractError(
                        f"{general['name']} contains {specific['name']}, which "
                        "has exclusions"
                    )
                g.add_exclusion(sp.pattern)
        return {"iclass": iclass, "condition": condition, "encodings": encodings}

    def encoding(self, row, names, fields, condition, iclass):
        name = row.get("encname")
        values = [td for td in row.findall("./td") if td.get("class") == "bitfield"]
        if len(values) != len(names):
            raise ExtractError(f"{name}: {len(values)} values for {len(names)} fields")
        for field, td in zip(names, values):
            if field not in fields:
                raise ExtractError(f"{name}: unknown field {field}")
            hibit, width = fields[field]
            condition = condition.conjoin(
                field_condition(hibit, width, td.text or "", name)
            )
            if condition is None:
                raise ExtractError(f"{name}: unsatisfiable row")
        if row.get("undef"):
            return {"name": name, "unallocated": True, "condition": condition}
        stem = row.get("iformfile")
        root = self.instruction_file(stem)
        iclasses = root.findall("./classes/iclass")
        found = [
            (ic, e)
            for ic in iclasses
            for e in ic.findall("./encoding")
            if e.get("name") == name
        ]
        if len(found) != 1:
            raise ExtractError(f"{name}: {len(found)} encodings in {stem}")
        ic, enc = found[0]
        for box in ic.find("./regdiagram").findall("./box"):
            condition = condition.conjoin(box_condition(box, f"{stem} {name}"))
            if condition is None:
                raise ExtractError(f"{name}: disagrees with {stem}")
        if enc.get("bitdiffs"):
            fields = diagram_fields(ic.find("./regdiagram"))
            fields.update(diagram_fields(enc))
            condition = condition.conjoin(
                expression_condition(enc.get("bitdiffs"), fields, f"{stem} {name}")
            )
            if condition is None:
                raise ExtractError(f"{name}: disagrees with its bit differences")
        # The function names follow bundler.py of herdtools7.
        function = "instr_" + stem[: -len(".xml")]
        if len(iclasses) > 1:
            function += "_" + ic.get("id")
        if self.functions is not None and function not in self.functions:
            raise ExtractError(f"{name}: the ASL does not define {function}")
        docvars = {d.get("key"): d.get("value") for d in ic.findall("./docvars/docvar")}
        variants = enc.findall("./arch_variants/arch_variant") or ic.findall(
            "./arch_variants/arch_variant"
        )
        if len(variants) > 1:
            raise ExtractError(f"{name}: {len(variants)} architecture variants")
        if not docvars.get("instr-class"):
            raise ExtractError(f"{name}: no instruction class in {stem}")
        result = {
            "name": name,
            "function": function,
            "condition": condition,
            "class": docvars["instr-class"],
        }
        if variants and variants[0].get("feature"):
            result["features"] = variants[0].get("feature")
        if self.functions is not None:
            features = undefined_without(
                self.functions[function], condition, f"{function} {name}"
            )
            if features:
                result["decode_features"] = features
        # The title of the instruction page, the label of the encoding on the
        # page, its mnemonic, and its assembly syntax, for readers of the tree.
        title = [td for td in row.findall("./td") if td.get("class") == "iformname"]
        if title and (title[0].text or "").strip():
            result["title"] = title[0].text.strip()
        if enc.get("label"):
            result["label"] = enc.get("label")
        encdocvars = {
            d.get("key"): d.get("value") for d in enc.findall("./docvars/docvar")
        }
        if encdocvars.get("mnemonic"):
            result["mnemonic"] = encdocvars["mnemonic"]
        template = enc.find("./asmtemplate")
        if template is not None:
            result["assembly"] = " ".join("".join(template.itertext()).split())
        return result

    def tree(self):
        root = Condition()
        children = [self.node(n, root) for n in self.hierarchy.findall("./node")]
        return {"name": "root", "condition": root, "children": children}


def status(cube, condition, loose):
    """Returns whether every word of a cube satisfies a condition (1), none
    does (0), or some do (None). A loose condition leaves should-be bits free."""
    pattern = condition.loose_pattern() if loose else condition.pattern
    if merge(cube, pattern) is None:
        return 0
    exclude = [e for e in condition.exclude if merge(cube, e) is not None]
    if any(contains(e, cube) for e in exclude):
        return 0
    if contains(pattern, cube) and not exclude:
        return 1
    return None


def walk(cube, conditions, visit):
    """Splits a cube on the bits the conditions fix until each condition holds
    on all or none of every part, and visits each part with the statuses."""
    statuses = [status(cube, c, loose) for c, loose in conditions]
    for (condition, loose), st in zip(conditions, statuses):
        if st is not None:
            continue
        pattern = condition.loose_pattern() if loose else condition.pattern
        for p in [pattern] + condition.exclude:
            for i, (a, b) in enumerate(zip(cube, p)):
                if a == "x" and b != "x":
                    walk(cube[:i] + "0" + cube[i + 1 :], conditions, visit)
                    walk(cube[:i] + "1" + cube[i + 1 :], conditions, visit)
                    return
    visit(cube, statuses)


def check(node):
    """Checks that the children of every node and the encodings of every class
    lie within it, are disjoint, and cover it, where the encodings of a class
    cover it apart from should-be bits."""
    parts = node.get("children") or node.get("encodings") or []
    if not parts:
        return
    label = node.get("name") or node.get("iclass")
    parent = node["condition"]
    loose = "encodings" in node
    names = [p.get("name") or p.get("iclass") for p in parts]
    conditions = [(parent, False)] + [(p["condition"], False) for p in parts]
    conditions += [(p["condition"], True) for p in parts]

    def visit(cube, statuses):
        if not statuses[0]:
            return
        exact = [n for n, st in zip(names, statuses[1 : len(parts) + 1]) if st]
        if len(exact) > 1:
            raise ExtractError(f"{cube} matches {', '.join(exact)}")
        if not any(statuses[len(parts) + 1 :] if loose else exact):
            raise ExtractError(f"{cube} matches no part of {label}")

    walk(parent.pattern, conditions, visit)
    for name, p in zip(names, parts):

        def inside(cube, statuses, name=name):
            if statuses[0] and not statuses[1]:
                raise ExtractError(f"{cube} of {name} lies outside {label}")

        walk(p["condition"].pattern, [(p["condition"], False), (parent, False)], inside)
        check(p)


def to_json(node):
    out = {}
    for key, value in node.items():
        if isinstance(value, Condition):
            out[key] = value.to_json()
        elif isinstance(value, list):
            out[key] = [to_json(v) if isinstance(v, dict) else v for v in value]
        else:
            out[key] = value
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("xml_dir")
    parser.add_argument("output")
    parser.add_argument("--asl", help="all_instructions.asl to check functions")
    args = parser.parse_args()

    functions = None
    if args.asl:
        with open(args.asl) as f:
            functions = decode_checks(f.read())
    match = re.search(r"(\d{4}-\d{2})$", os.path.normpath(args.xml_dir))
    try:
        extractor = Extractor(args.xml_dir, functions)
        tree = extractor.tree()
        check(tree)
    except ExtractError as error:
        print(f"encodings.py: error: {error}", file=sys.stderr)
        return 1
    document = {
        "format": 1,
        "isa": extractor.isa,
        "release": match.group(1) if match else None,
        "root": to_json(tree),
    }
    with open(args.output, "w") as f:
        json.dump(document, f, indent=1)
        f.write("\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
