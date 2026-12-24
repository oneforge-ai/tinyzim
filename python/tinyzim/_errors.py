from tinyzim._native import (
    ERR_FORMAT,
    ERR_IO,
    ERR_NOMEM,
    ERR_NOT_FOUND,
    OK,
    library,
)


class ZimError(RuntimeError):
    def __init__(self, message, code=ERR_FORMAT):
        super().__init__(message)
        self.code = code


class ZimIOError(ZimError, OSError):
    pass


class ZimKeyError(ZimError, KeyError):
    def __init__(self, key):
        super().__init__(key, ERR_NOT_FOUND)


def check(code, subject):
    if code == OK:
        return
    message = f"{subject}: {library.tz_strerror(code).decode()}"
    if code == ERR_NOMEM:
        raise MemoryError(message)
    if code == ERR_IO:
        raise ZimIOError(message, code)
    raise ZimError(message, code)
