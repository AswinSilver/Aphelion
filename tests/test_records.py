"""End-to-end tests for the Records language feature.

Records are declared with the contextual keyword ``record`` and constructed
with ``assemble``.  The tests exercise the lexer/parser, semantic checks,
compiler, bytecode serializer/disassembler, and the reference-counted VM
representation together through the same CLI a user runs.
"""

from __future__ import annotations

import struct
import subprocess
from pathlib import Path

import pytest

from test_core_checks import core_executable  # noqa: F401 - shared C driver fixture
from test_reliability import apb


ROOT = Path(__file__).resolve().parents[1]
ASSEMBLE = 47
GET_FIELD = 48
SET_FIELD = 49


def text_constant(text: str) -> bytes:
    data = text.encode("utf-8")
    return b"\x04" + struct.pack("<I", len(data)) + data


def run_cli(
    executable: Path,
    *args: str,
    input_text: str | None = None,
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [str(executable), *args],
        cwd=ROOT,
        capture_output=True,
        text=True,
        input=input_text,
        check=False,
        timeout=5,
    )


def write_program(tmp_path: Path, name: str, source: str) -> Path:
    path = tmp_path / name
    path.write_text(source, encoding="utf-8")
    return path


def run_source(executable: Path, tmp_path: Path, source: str):
    path = write_program(tmp_path, "records.agne", source)
    return run_cli(executable, "run", str(path))


def check_source(executable: Path, tmp_path: Path, source: str):
    path = write_program(tmp_path, "records.agne", source)
    return run_cli(executable, "check", str(path))


def test_record_construction_access_and_formatting(
    aphelion_executable: Path, tmp_path: Path
) -> None:
    source = """
record Point {
  x: whole
  y: whole
}

record Segment {
  start: Point
  end: Point
  label: text
}

forge p = assemble Point { x: 1, y: 2 }
forge s = assemble Segment {
  start: p
  end: assemble Point { x: 3, y: 4 }
  label: "diag"
}
reveal(p.x)
reveal(s.start.y)
reveal(s.end.x)
reveal(s.label)
reveal(kind(p))
reveal(to_text(s))
"""
    result = run_source(aphelion_executable, tmp_path, source)

    assert result.returncode == 0, result.stderr
    assert result.stdout.splitlines() == [
        "1",
        "2",
        "3",
        "diag",
        "record",
        'Segment { start: Point { x: 1, y: 2 }, '
        'end: Point { x: 3, y: 4 }, label: "diag" }',
    ]


def test_shift_record_field_assignment_is_copy_on_write(
    aphelion_executable: Path, tmp_path: Path
) -> None:
    source = """
record Point {
  x: whole
  y: whole
}

shift p = assemble Point { x: 1, y: 2 }
shift alias = p
p.x = 10
reveal(p.x)
reveal(alias.x)
reveal(alias.y)
p.y = p.x + alias.y
reveal(p.y)
"""
    result = run_source(aphelion_executable, tmp_path, source)

    assert result.returncode == 0, result.stderr
    assert result.stdout.splitlines() == ["10", "1", "2", "12"]


def test_nested_record_field_assignment_updates_only_that_path(
    aphelion_executable: Path, tmp_path: Path
) -> None:
    source = """
record Point {
  x: whole
  y: whole
}

record Line {
  start: Point
  end: Point
  label: text
}

shift p = assemble Point { x: 1, y: 2 }
shift l = assemble Line {
  start: p
  end: assemble Point { x: 3, y: 4 }
  label: "diag"
}
shift original = l
l.start.x = 10
reveal(l.start.x)
reveal(l.start.y)
reveal(l.end.x)
reveal(original.start.x)
reveal(p.x)
"""
    result = run_source(aphelion_executable, tmp_path, source)

    assert result.returncode == 0, result.stderr
    assert result.stdout.splitlines() == ["10", "2", "3", "1", "1"]


def test_record_parameters_returns_and_structural_equality(
    aphelion_executable: Path, tmp_path: Path
) -> None:
    source = """
record Point {
  x: whole
  y: whole
}

orbit move(p: Point, dx: whole) -> Point {
  yield assemble Point { x: p.x + dx, y: p.y }
}

forge a = assemble Point { x: 1, y: 2 }
forge b = move(a, 2)
forge c = assemble Point { x: 3, y: 2 }
reveal(b.x)
reveal(b == c)
reveal(a == b)
"""
    result = run_source(aphelion_executable, tmp_path, source)

    assert result.returncode == 0, result.stderr
    assert result.stdout.splitlines() == ["3", "bright", "dim"]


def test_records_survive_bytecode_compile_and_disassembly(
    aphelion_executable: Path, tmp_path: Path
) -> None:
    source = write_program(
        tmp_path,
        "records_roundtrip.agne",
        """
record Pair {
  left: whole
  right: whole
}
shift pair = assemble Pair { left: 1, right: 2 }
pair.right = 7
reveal(pair.left + pair.right)
""",
    )

    compile_result = run_cli(aphelion_executable, "compile", str(source))
    assert compile_result.returncode == 0, compile_result.stderr
    bytecode = source.with_suffix(".apb")
    assert bytecode.exists()

    disassembly = run_cli(aphelion_executable, "disasm", str(bytecode))
    assert disassembly.returncode == 0, disassembly.stderr
    assert "ASSEMBLE" in disassembly.stdout
    assert "GET_FIELD" in disassembly.stdout
    assert "SET_FIELD" in disassembly.stdout


def test_records_can_cross_module_boundaries(
    aphelion_executable: Path, tmp_path: Path
) -> None:
    write_program(
        tmp_path,
        "geometry.agne",
        """
record Point {
  x: whole
  y: whole
}
orbit origin() -> Point {
  yield assemble Point { x: 0, y: 0 }
}
""",
    )
    program = write_program(
        tmp_path,
        "main.agne",
        'summon "geometry"\n'
        "forge p = origin()\n"
        "reveal(p.x)\n"
        "reveal(p == assemble Point { x: 0, y: 0 })\n",
    )

    result = run_cli(aphelion_executable, "run", str(program))

    assert result.returncode == 0, result.stderr
    assert result.stdout.splitlines() == ["0", "bright"]


@pytest.mark.parametrize(
    ("source", "message"),
    [
        (
            """
record Point {
  x: whole
}
forge p = assemble Point { x: 1, y: 2 }
""",
            "has no field 'y'",
        ),
        (
            """
record Point {
  x: whole
  y: whole
}
forge p = assemble Point { x: 1 }
""",
            "is missing field 'y'",
        ),
        (
            """
record Point {
  x: whole
}
forge p = assemble Point { x: 1, x: 2 }
""",
            "is initialized twice",
        ),
        (
            """
record Point {
  x: whole
}
forge p = assemble Point { x: "text" }
""",
            "has type text; expected whole",
        ),
        (
            """
record Point {
  x: whole
}
forge p = assemble Point { x: 1 }
reveal(p.missing)
""",
            "has no field 'missing'",
        ),
        (
            """
record Point {
  x: whole
}
forge p = assemble Point { x: 1 }
p.x = 2
""",
            "cannot assign a field of immutable name 'p'",
        ),
        (
            """
record Point {
  x: whole
}
forge p = assemble Point { x: 1 }
p.x = "text"
""",
            "cannot assign text to field 'x' of type whole",
        ),
        (
            """
forge x = 1
x.field = 2
""",
            "field assignment requires a record",
        ),
        (
            """
record Node {
  next: Node
}
""",
            "recursive record type 'Node' is not supported",
        ),
        (
            """
record Point {
  x: Missing
}
""",
            "unknown record type 'Missing'",
        ),
        (
            """
record Point {
  x: whole
  x: whole
}
""",
            "duplicate record field 'x'",
        ),
        (
            """
record Empty {
}
""",
            "must declare at least one field",
        ),
        (
            """
record Point {
  x: whole
}
record Point {
  y: whole
}
""",
            "duplicate record type 'Point'",
        ),
        (
            """
record Point {
  x: whole
}
forge p = assemble Point { x: 1 }
forge ps = [p]
""",
            "list elements must be scalar",
        ),
    ],
)
def test_record_diagnostics(
    aphelion_executable: Path, tmp_path: Path, source: str, message: str
) -> None:
    result = check_source(aphelion_executable, tmp_path, source)

    assert result.returncode != 0
    assert message in result.stderr


def test_record_field_assignment_only_accepts_set_operator(
    aphelion_executable: Path, tmp_path: Path
) -> None:
    source = """
record Counter {
  value: whole
}
shift counter = assemble Counter { value: 1 }
counter.value += 1
"""
    result = check_source(aphelion_executable, tmp_path, source)

    assert result.returncode != 0
    assert "record fields support only '=' assignment" in result.stderr


def test_records_do_not_break_contextual_identifier_use(
    aphelion_executable: Path, tmp_path: Path
) -> None:
    source = """
shift record = 1
shift assemble = 2
reveal(record + assemble)
"""
    result = run_source(aphelion_executable, tmp_path, source)

    assert result.returncode == 0, result.stderr
    assert result.stdout.splitlines() == ["3"]


@pytest.mark.parametrize(
    ("data", "message"),
    [
        (apb([(ASSEMBLE, 0, 1)]), "invalid ASSEMBLE operand"),
        (
            apb([(ASSEMBLE, 0, 0)], constants=text_constant("Point"), count=1),
            "invalid ASSEMBLE operand",
        ),
        (
            apb([(GET_FIELD, 3, 0)], constants=text_constant("x"), count=1),
            "field name constant is out of range",
        ),
        (
            apb(
                [(SET_FIELD, 0, 0)],
                constants=b"\x01" + struct.pack("<q", 1),
                count=1,
            ),
            "field name must be nonempty NUL-free text",
        ),
    ],
)
def test_malformed_record_bytecode_is_rejected(
    aphelion_executable: Path, tmp_path: Path, data: bytes, message: str
) -> None:
    path = tmp_path / "invalid-records.apb"
    path.write_bytes(data)

    result = run_cli(aphelion_executable, "disasm", str(path))

    assert result.returncode == 1
    assert message in result.stderr


def test_raw_record_bytecode_roundtrip_and_cleanup(
    core_executable: Path, tmp_path: Path
) -> None:
    constants = text_constant("Point") + text_constant("x") + b"\x01" + struct.pack(
        "<q", 2
    )
    instructions = [
        (1, 1, 0),  # CONSTANT field name "x"
        (1, 2, 0),  # CONSTANT value 2
        (ASSEMBLE, 0, 1),
        (GET_FIELD, 1, 0),
        (31, 0, 0),  # REVEAL
        (0, 0, 0),  # HALT
    ]
    path = tmp_path / "raw-records.apb"
    path.write_bytes(apb(instructions, constants=constants, count=3))

    result = subprocess.run(
        [str(core_executable), str(path)],
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=5,
    )

    assert result.returncode == 0, result.stderr
    assert result.stdout == "2\n"
