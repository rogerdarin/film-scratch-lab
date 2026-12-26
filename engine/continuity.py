"""Whole-shot continuity on frozen source decisions. No scene times here.
Positions follow the five-column scan. Motion rows are (v0, v1, f0, f1),
with zero meaning no veto, and f indicating frame-to-frame variation.
"""


def positions(p):
    """Yield (slot, column, track kind) for each present proposal in scan row p.

    Slots are zero-based. Column identity and the encoded score distinguish
    a persistent track from a short burst even when a second line appears.
    """
    # A full-width line can change storage slots if a left line appears.
    # Independent short bursts have their own history.
    if p[0] >= 0:
        yield 0, p[0], ("left" if 116 <= p[0] <= 320 else "wide")
    if p[4] >= 0:
        yield 1, p[4], (("left" if 116 <= p[4] <= 320 else "wide") if p[2] >= 500 else "burst")


# The second persistent scratch crossed the sky near x = 583 in this transfer.
# These are inclusive limits. A burst goes through a different evidence test.
SECOND_LINE = (570, 620)


def smooth_decisions(plan, local):
    """Return one final (veto1, veto2, flicker1, flicker2) tuple per frame.

    plan contains five-field scan rows and local the matching four-field
    motion rows. Both lists must cover the same clip in display order.
    Passes read frozen inputs so bridging cannot create its own support.
    A zero veto authorises a candidate only if that slot has a column.
    """
    if len(plan) != len(local):
        raise ValueError("Scan and motion lengths differ.")
    paths = [tuple(positions(p)) for p in plan]
    frame_count = len(plan)

    def nearby(i, x, kind, limit, dist):
        """Yield side, distance, frame and slot for matching tracks around i.

        Look up to limit frames in each direction within dist columns. Stop at
        a detected cut. Earlier frames have side 0 and later frames side 1.
        One frame can supply at most one vote for this track.
        """
        for side, direction in enumerate((-1, 1)):
            for distance in range(1, limit + 1):
                neighbour = i + direction * distance
                if (
                    neighbour < 0
                    or neighbour >= frame_count
                    or plan[max(neighbour, neighbour - direction)][3]
                ):
                    break
                # At most one vote per frame, even on a two-line proposal.
                for other_slot, other_column, other in paths[neighbour]:
                    if other == kind and abs(x - other_column) <= dist:
                        yield side, distance, neighbour, other_slot
                        break

    # Restrict persistent tracks, independent of storage slot. A short
    # burst has different evidence. Keep stronger motion/margin vetoes.
    position_checked = list(local)
    for i, tracks in enumerate(paths):
        for slot, x, kind in tracks:
            if (
                kind == "wide"
                and not SECOND_LINE[0] <= x <= SECOND_LINE[1]
                and local[i][slot] in (0, 2, 3, 4)
            ):
                row = list(position_checked[i])
                row[slot] = 8
                row[slot + 2] = 0
                position_checked[i] = tuple(row)
    local = position_checked
    # Never let a recovered frame act as support for a further recovery.
    bridged = list(local)
    for i, tracks in enumerate(paths):
        for current_slot, x, kind in tracks:
            if local[i][current_slot] not in (2, 3, 4):
                continue
            accepted_per_side = [0, 0]
            nearest_distance = [100, 100]
            motion_vetoes = 0
            # Search up to 60 frames each way within eight pixels, inside this shot.
            for side, distance, neighbour, other_slot in nearby(i, x, kind, 60, 8):
                if not local[neighbour][other_slot]:
                    if accepted_per_side[side] == 0:
                        nearest_distance[side] = distance
                    accepted_per_side[side] += 1
                elif local[neighbour][other_slot] in (1, 5):
                    motion_vetoes += 1
            # Require eight accepted frames per side. The two nearest distances add up to
            # the separation between the supporting pictures, so 42 permits a gap
            # of 41 frames. At a 3-to-1 tie we keep the veto.
            # See docs/thresholds.md for units and the boundary tests.
            if (
                min(accepted_per_side) >= 8
                and sum(nearest_distance) <= 42
                and 3 * motion_vetoes < sum(accepted_per_side)
            ):
                row = list(bridged[i])
                row[current_slot] = 0
                row[current_slot + 2] = 1
                bridged[i] = tuple(row)
    # A second, independent snapshot prevents cascaded deletions.
    final = bridged[:]
    for i, tracks in enumerate(paths):
        for current_slot, x, kind in tracks:
            if bridged[i][current_slot]:
                continue
            accepted_votes = rejected_votes = 0
            # Use a shorter, wider window to challenge an isolated acceptance.
            for _, _, neighbour, other_slot in nearby(i, x, kind, 25, 20):
                if bridged[neighbour][other_slot]:
                    rejected_votes += 1
                else:
                    accepted_votes += 1
            # Require both a minimum sample and a strong local majority. The +1
            # makes a lone acceptance harder to overturn on scant evidence.
            if rejected_votes >= 10 and rejected_votes >= 3 * (accepted_votes + 1):
                row = list(final[i])
                row[current_slot] = 7
                row[current_slot + 2] = 0
                final[i] = tuple(row)
    return final
