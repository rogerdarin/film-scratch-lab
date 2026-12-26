"""Map reviewed intervals onto a 25 fps timeline. Half-open, zero based."""

import re


def frame(stamp):
    """Parse [HH:]MM:SS with optional decimal seconds into a zero-based frame.

    A fractional part denotes elapsed seconds. Reject values between 40 ms
    boundaries instead of rounding a cut into the neighbouring shot.
    """
    match = re.fullmatch(r"(?:(\d+):)?(\d{1,2}):([0-5]\d)(?:\.(\d{1,3}))?", stamp)
    if not match:
        raise ValueError("expected [hh:]mm:ss with optional decimal seconds")
    hours, minutes, seconds, fraction = match.groups()
    milliseconds = int((fraction or "0").ljust(3, "0"))
    if hours is not None and int(minutes) >= 60:
        raise ValueError("invalid minutes")
    if milliseconds % 40:
        raise ValueError("use a time on a 0.04 s frame boundary")
    return 25 * (3600 * int(hours or 0) + 60 * int(minutes) + int(seconds)) + milliseconds // 40


def rules(text, count):
    """Expand UTF-8 rule text to two lists of length count in presentation order.

    Base values are −2 for automatic, −1 for skip, or a column for repair.
    Finish tuples hold thin X, fold X, age and duration in frames. Disabled
    columns are −1. A skip may coexist with thin. End times are exclusive.
    Invalid positions, times or overlaps raise ValueError with a line number.
    """
    base = [-2] * count  # automatic = -2, keep source = -1, otherwise repair x
    finish = [(-1, -1, 0, 0)] * count
    # Margins correspond to different read footprints. The fold pass takes
    # 64 columns starting at X − 30. The thin pass searches X ± 3 and reads
    # nine more pixels per side. These bounds assume 1,488 columns.
    columns = {"repair": (64, 1424), "thin": (12, 1475), "fold": (30, 1454)}
    for number, line in enumerate(text.splitlines(), 1):
        words = line.split("#", 1)[0].split()
        if not words:
            continue
        try:
            mode = words[0]
            if not (
                (mode == "skip" and len(words) == 3) or (mode in columns and len(words) == 4)
            ):
                raise ValueError("use skip START END or repair/thin/fold START END X")
            start, end = map(frame, words[1:3])
            if not 0 <= start < end <= count:
                raise ValueError("empty interval or outside clip")
            x = -1
            if mode != "skip":
                x = int(words[3])
                first_column, last_column = columns[mode]
                if not first_column <= x <= last_column:
                    raise ValueError(
                        f"expected a zero-based column from {first_column} to {last_column}"
                    )
            for i in range(start, end):
                if mode in ("skip", "repair"):
                    if base[i] != -2 or finish[i][1] >= 0 or (x >= 0 and finish[i][0] >= 0):
                        raise ValueError("conflicting instructions")
                    base[i] = x
                else:
                    if (
                        finish[i][0] >= 0
                        or finish[i][1] >= 0
                        or base[i] >= 0
                        or (mode == "fold" and base[i] == -1)
                    ):
                        raise ValueError("conflicting instructions")
                    finish[i] = (
                        (x, -1, 0, 0) if mode == "thin" else (-1, x, i - start, end - start)
                    )
        except ValueError as e:
            raise ValueError(f"rules line {number} — {e}") from e
    return base, finish
