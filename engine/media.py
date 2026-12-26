"""Local FFmpeg transport for this case study's transfer format."""

import json
import os
import shutil
import subprocess as sp

WIDTH, HEIGHT = 1488, 1080
FF = ["ffmpeg", "-hide_banner", "-v", "error", "-nostdin", "-xerror"]
# Keep executables supplied by the caller first. Add the two usual Homebrew locations.
os.environ["PATH"] = os.environ.get("PATH", os.defpath) + ":/opt/homebrew/bin:/usr/local/bin"


def require(ok, reason):
    """Raise RuntimeError with reason if a pipeline invariant fails."""
    if not ok:
        raise RuntimeError(reason)


def read(args):
    """Run one command without a shell or interactive input and return stdout bytes.

    A nonzero exit raises CalledProcessError. Leave diagnostics on stderr.
    """
    return sp.check_output(list(map(str, args)), stdin=sp.DEVNULL)


def probe(path):
    """Return the FFprobe format, chapter and stream dictionaries for path."""
    return json.loads(
        read(
            [
                "ffprobe",
                "-v",
                "error",
                "-show_format",
                "-show_chapters",
                "-show_streams",
                "-of",
                "json",
                path,
            ]
        )
    )


def first_video(meta):
    """Return the first video stream from probe metadata, or an empty mapping."""
    return next((s for s in meta["streams"] if s["codec_type"] == "video"), {})


def validate(meta):
    """Validate stream layout and return the sole video stream dictionary.

    The engine assumes unrotated, progressive 1488 × 1080 8-bit 4:2:0
    pictures. Unspecified field order and sample aspect may pass. Check
    actual cadence separately with timestamps before using a frame index.
    """
    require(
        sum(s.get("codec_type") == "video" for s in meta["streams"]) == 1,
        "Expected exactly one video track.",
    )
    video = first_video(meta)
    require(
        "matroska" in meta["format"]["format_name"]
        and (video.get("width"), video.get("height"), video.get("pix_fmt"))
        == (WIDTH, HEIGHT, "yuv420p")
        and video.get("field_order", "unknown") in ("unknown", "progressive")
        and video.get("sample_aspect_ratio", "1:1") in ("1:1", "N/A")
        and not video.get("disposition", {}).get("attached_pic"),
        "Expected a 1488 × 1080, progressive, square-pixel, 8-bit 4:2:0 MKV.",
    )
    require(
        not any(d.get("rotation", 0) for d in video.get("side_data_list", [])),
        "Rotated video is not supported.",
    )
    require(
        video.get("time_base") == "1/1000", "This edition expects millisecond MKV timestamps."
    )
    return video


def timestamps(path):
    """Return video packet presentation times sorted into display order, in ms.

    Call after validate. One packet must represent one picture. Allow a late
    last packet by 40 or 80 ms to cover a reordered excerpt boundary. Preserve
    the initial offset and last timestamp during muxing.
    """
    data = read(
        [
            "ffprobe",
            "-v",
            "error",
            "-select_streams",
            "v:0",
            "-show_entries",
            "packet=pts",
            "-of",
            "default=noprint_wrappers=1:nokey=0",
            path,
        ]
    )
    pts = sorted(int(x[4:]) for x in data.splitlines() if x.startswith(b"pts="))
    # An excerpt cut on a reordered frame can have one late final packet.
    # Keep its original PTS. No frame is inserted or discarded.
    require(
        pts
        and pts[0] >= 0
        and all(p == pts[0] + 40 * i for i, p in enumerate(pts[:-1]))
        and pts[-1] - pts[0] - 40 * (len(pts) - 1) in (0, 40, 80),
        "The source has missing or irregular video timestamps. This tool expects a continuous 25 fps track. No timing changes were made.",
    )
    return pts


def inventory(meta):
    """Return ordered non-video track descriptors and chapter spans for comparison.

    Each track records type, codec, language, attachment name and forced/default
    flags. Each chapter records start and end in milliseconds and its title.
    This check covers selected properties only.
    """
    # Track data are stream-copied. Verify stream layout, languages and chapter times.
    streams = []
    first = True
    for stream in meta["streams"]:
        if stream["codec_type"] == "video" and first:
            first = False
            continue
        tags = stream.get("tags", {})
        disposition = stream.get("disposition", {})
        streams.append(
            (
                stream["codec_type"],
                stream.get("codec_name"),
                tags.get("language", "und"),
                tags.get("filename", ""),
                int(disposition.get("forced", 0)),
                int(disposition.get("default", 0)),
            )
        )
    chapters = [
        (
            round(float(chapter["start_time"]) * 1000),
            round(float(chapter["end_time"]) * 1000),
            chapter.get("tags", {}).get("title", ""),
        )
        for chapter in meta.get("chapters", [])
    ]
    return streams, chapters


def signature(path):
    """Return device, inode, size and mtime in ns to catch input changes mid-run.

    This is a filesystem snapshot. It does not read or hash media bytes.
    """
    st = path.stat()
    return [st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns]


def span(n):
    """Format a nonnegative zero-based frame number as elapsed HH:MM:SS.ss at 25 fps."""
    hours, n = divmod(int(n), 90000)
    minutes, n = divmod(n, 1500)
    seconds, frames = divmod(n, 25)
    return f"{hours:02d}:{minutes:02d}:{seconds:02d}.{frames * 4:02d}"


def raw_input():
    """Return FFmpeg input arguments for packed planar Y, U, V frames on stdin."""
    return [
        "-f",
        "rawvideo",
        "-video_size",
        "1488x1080",
        "-framerate",
        "25",
        "-pixel_format",
        "yuv420p",
        "-i",
        "pipe:0",
    ]


def color_tags(v):
    """Translate known FFprobe colour tags to H.264 bitstream filter arguments.

    Return an empty list when there is nothing to signal. Unsupported explicit
    matrix, transfer or primary codes stop processing. Pixel values are untouched.
    """
    codes = {
        "bt709": 1,
        "bt470bg": 5,
        "smpte170m": 6,
        "smpte240m": 7,
        "bt2020": 9,
        "bt2020nc": 9,
        "bt2020c": 10,
        "bt2020-10": 14,
        "bt2020-12": 15,
        "bt470m": 4,
        "gamma22": 4,
        "gamma28": 5,
    }
    vals = []
    for k, name in [
        ("color_primaries", "colour_primaries"),
        ("color_transfer", "transfer_characteristics"),
        ("color_space", "matrix_coefficients"),
    ]:
        if v.get(k) in codes:
            vals.append(name + "=" + str(codes[v[k]]))
        else:
            require(
                v.get(k, "unknown") == "unknown",
                "Unsupported colour metadata. The input was left alone.",
            )
    if v.get("color_range") in ("tv", "pc"):
        vals.append("video_full_range_flag=" + str(int(v["color_range"] == "pc")))
    return ["-bsf:v:0", "h264_metadata=" + ":".join(vals)] if vals else []


def launch(cmds, output=None, watch=None):
    """Run a sequence of argument lists as one pipe. Require every child to succeed.

    The first process reads from the null device. output may be a binary
    file for the final stdout. If watch is set, poll its free space every
    three seconds while waiting. Terminate remaining children on errors.
    """
    children = []
    try:
        for i, command in enumerate(cmds):
            upstream = children[-1].stdout if children else sp.DEVNULL
            process = sp.Popen(
                list(map(str, command)),
                stdin=upstream,
                stdout=sp.PIPE if i + 1 < len(cmds) else output,
            )
            children.append(process)
            if i:
                upstream.close()
        while children[-1].poll() is None:
            try:
                children[-1].wait(timeout=3)
            except sp.TimeoutExpired:
                if watch is not None:
                    # This is a low-space stop during encoding. It cannot predict final size.
                    require(
                        shutil.disk_usage(watch).free > 512 * 1024**2,
                        "Less than 512 MiB remains on the output disk. Free more space and run again.",
                    )
        for process in reversed(children):
            require(process.wait() == 0, "Video processing failed. See the message above.")
    finally:
        for process in reversed(children):
            if process.poll() is None:
                process.terminate()
            try:
                process.wait(timeout=3)
            except sp.TimeoutExpired:
                process.kill()
                process.wait()


def decode(src):
    """Return the base decoder arguments for the first video in src.

    Keep display cadence and unrotated pixels. The caller supplies an output
    format and sink, either the luma-only scan or the complete YUV render.
    """
    return FF + [
        "-threads",
        "4",
        "-noautorotate",
        "-i",
        src,
        "-map",
        "0:v:0",
        "-an",
        "-sn",
        "-dn",
        "-fps_mode",
        "passthrough",
    ]


def raw(src):
    """Return the command writing decoded yuv420p pictures from src to stdout."""
    return decode(src) + ["-pix_fmt", "yuv420p", "-f", "rawvideo", "pipe:1"]


def render(core, src, tmp, meta, pts, part):
    """Stream src through the engine and lossless encoder into temporary part.

    tmp must contain the scan plan and its three decision sidecars. The
    validated metadata and millisecond pts control remuxing. Copy the other
    streams and chapters from src. Require one four-byte CRC per picture.
    """
    video = first_video(meta)
    chains = [raw(src), [core, "render", tmp / "plan.txt", tmp / "checks.bin"]]

    # A video-only Matroska pipe gives the lossless H.264 stream a millisecond time base.
    # Reapply the original video offset, then copy all other tracks at their original times.
    chains.append(
        FF
        + raw_input()
        + [
            "-vf",
            "setsar=1",
            "-an",
            "-c:v",
            "libx264",
            "-preset",
            "medium",
            "-qp",
            "0",
            "-pix_fmt",
            "yuv420p",
            "-threads",
            "5",
            "-fps_mode",
            "passthrough",
            "-f",
            "matroska",
            "pipe:1",
        ]
    )
    mux = FF + [
        "-n",
        "-copyts",
        "-itsoffset",
        f"{pts[0] / 1000:.3f}",
        "-i",
        "pipe:0",
        "-i",
        src,
        "-map",
        "0:v:0",
        "-map",
        "1",
        "-map",
        "-1:v:0",
        "-map_metadata",
        "1",
        "-map_chapters",
        "1",
        "-c",
        "copy",
        "-avoid_negative_ts",
        "disabled",
    ]
    for output_index, stream in enumerate(
        [video] + [stream for stream in meta["streams"] if stream["index"] != video["index"]]
    ):
        mux += ["-map_metadata:s:" + str(output_index), "1:s:" + str(stream["index"])]
        disposition = "+".join(k for k, val in stream.get("disposition", {}).items() if val)
        mux += ["-disposition:" + str(output_index), disposition or "0"]
    for k in (
        "BPS",
        "NUMBER_OF_BYTES",
        "_STATISTICS_WRITING_APP",
        "_STATISTICS_WRITING_DATE_UTC",
        "_STATISTICS_TAGS",
    ):
        mux += ["-metadata:s:v:0", k + "="]
    tags = color_tags(video)
    # The intermediate pipe starts at zero. The offset restores source time.
    # Adjust only the exceptional late final packet permitted by timestamps.
    nominal_last_pts = pts[0] + 40 * (len(pts) - 1)
    if pts[-1] != nominal_last_pts:
        adjustment = rf"setts=pts=if(eq(PTS\,{nominal_last_pts})\,{pts[-1]}\,PTS)"
        tags = ["-bsf:v:0", ",".join(([tags[-1]] if tags else []) + [adjustment])]
    chains.append(mux + tags + [part])

    launch(chains, watch=part.parent)
    require(
        (tmp / "checks.bin").stat().st_size == 4 * len(pts),
        "Could not record every frame checksum.",
    )


def verify(src, part, core, tmp, meta, pts):
    """Check the temporary MKV against the input inventory and planned pixels.

    Use source metadata and pts for colour, track and timing checks. Pipe
    every decoded output frame to core for comparison with checks.bin.
    Raise on mismatch. Neither a good checksum nor a matching timeline
    establishes that the chosen correction was visually appropriate.
    """
    final = probe(part)
    output_video = validate(final)
    require(timestamps(part) == pts, "Output video timing changed.")
    require(inventory(final) == inventory(meta), "Tracks, dispositions or chapters changed.")
    source_video = first_video(meta)
    for key in ("color_range", "color_space", "color_transfer", "color_primaries"):
        if key in source_video and source_video[key] != "unknown":
            require(source_video[key] == output_video.get(key), "A video colour tag changed.")
    launch([raw(part), [core, "verify", tmp / "checks.bin"]])
