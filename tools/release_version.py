import re
import subprocess
import sys

STABLE = re.compile(r"v(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})\Z")


def parse(tag):
    return tuple(map(int, tag[1:].split("."))) if STABLE.fullmatch(tag) else None


def select(tags, current_tags, requested=""):
    stable = {tag: parse(tag) for tag in tags if parse(tag) is not None}
    current = set(current_tags) & stable.keys()
    highest = max(stable.values(), default=None)
    if requested:
        version = parse(requested)
        if version is None:
            raise ValueError("Expected vX.Y.Z with no leading zeroes")
        if requested in stable and requested not in current:
            raise ValueError("Tag belongs to a different commit")
        if requested not in current and highest is not None and version <= highest:
            raise ValueError("Choose a newer stable version")
        return requested
    if current:
        return max(current, key=stable.get)
    if highest is None:
        return "v1.0.0"
    major, minor, patch = highest
    if patch >= 999999:
        raise ValueError("Set the next minor or major version explicitly")
    return f"v{major}.{minor}.{patch + 1}"


def git_tags(*args):
    return subprocess.check_output(["git", "tag", *args], text=True).splitlines()


if __name__ == "__main__":
    try:
        print(select(git_tags("--list"), git_tags("--points-at", "HEAD"),
                     sys.argv[1] if len(sys.argv) > 1 else ""))
    except ValueError as exc:
        sys.exit(str(exc))
