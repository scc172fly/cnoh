"""File exchange with the native Windows validation sessions."""

import time


def write_game_request(path, commands):
    temporary = path.with_suffix(".tmp")
    temporary.write_text(commands, encoding="ascii")
    deadline = time.monotonic() + 2
    while True:
        try:
            temporary.replace(path)
            return
        except PermissionError:
            if time.monotonic() >= deadline:
                raise
            # The game can briefly hold the previous script open while polling.
            time.sleep(0.025)


def read_log_chunk(path, offset=0):
    try:
        with path.open("rb") as log:
            wide = log.read(2) == b"\xff\xfe"
            if offset > log.seek(0, 2):
                offset = 0
            log.seek(offset)
            data = log.read()
    except FileNotFoundError:
        return "", 0
    newline = b"\n\0" if wide else b"\n"
    end = data.rfind(newline)
    while wide and end >= 0 and end % 2:
        end = data.rfind(newline, 0, end)
    if end < 0:
        return "", offset
    end += len(newline)
    encoding = "utf-16-le" if wide else "utf-8"
    text = data[:end].decode(encoding, errors="replace")
    if not offset and wide:
        text = text.lstrip("\ufeff")
    return text, offset + end


def read_log(path):
    return read_log_chunk(path)[0]
