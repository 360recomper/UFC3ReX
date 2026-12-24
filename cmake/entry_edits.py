"""Apply release edits to the expected generated unit without changing the original."""
from pathlib import Path
from hashlib import sha256
import json
import sys

def apply(source, output):
    rules = json.loads(Path(__file__).with_suffix(".json").read_bytes())[source.name]
    text = source.read_text(encoding="utf-8")
    if sha256(text.encode()).hexdigest() != rules["input"]:
        raise ValueError(f"Unexpected generated input {source.name}. Check the SDK and generator version.")
    lines = text.splitlines(keepends=True)
    for index, insertion in reversed(rules["insert"]):
        lines.insert(index, insertion)
    result = "".join(lines).encode()
    if sha256(result).hexdigest() != rules["output"]:
        raise ValueError(f"Failed to verify edits to {source.name}")
    output.write_bytes(result)

if __name__ == "__main__":
    apply(Path(sys.argv[1]), Path(sys.argv[2]))
