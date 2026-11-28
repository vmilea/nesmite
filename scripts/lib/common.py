"""Failing with a message, and reading and writing files."""

import sys


def fail(message):
    sys.exit(f"Error: {message}")


def read_file(path, what):
    """The file's bytes, or fails with the reason."""
    try:
        with open(path, "rb") as f:
            return f.read()
    except OSError as e:
        fail(f"Couldn't read {what} {path}: {e.strerror}")


def write_file(path, data, what):
    """Writes the bytes, or fails with the reason."""
    try:
        with open(path, "wb") as f:
            f.write(data)
    except OSError as e:
        fail(f"Couldn't write {what} {path}: {e.strerror}")
