"""Runs one of the Python reference's own comparisons, knowing what the programs have been given since.

The reference is frozen (docs/DEVELOPER.md, "The Python reference"), and its comparisons ask for the same members in
every answer. A member added to an answer afterwards is named here, with where it belongs. It may be missing from the
reference's answer; everything else in the answer is still compared, and so is a named member the reference has too.

    python validation/compare_with_reference.py reference/validation/server_route_parity.py --server kerfkite-studio
"""

import asyncio
import json
import runpy
import sys
from pathlib import Path

ADDED = {
    # After 0.8.1: the page shows the version it talks to.
    '/api/session': {'version'},
    # After 0.8.1: what the operator has to do after an alarm, a restart or a refusal, and where the tool is on the work.
    # How many connections there have been, and for a phone the moment its status was read.
    '/api/status': {
        'as_of',
        'connections',
        'notice',
        'notices',
        'position_lost',
        'recoverable',
        'stops',
        'work_position',
        'zero_axes',
    },
}


def without_added(route, reference, native):
    """The native answer without the members added to this route's answers that the reference does not have."""
    if not isinstance(reference, dict) or not isinstance(native, dict):
        return native
    return {k: v for k, v in native.items() if k in reference or k not in ADDED.get(route, ())}


def workstation(module):
    record = module['Tally'].record

    def known(tally, label, reference, native, compare=None):
        route = label.split(' ')[0]
        if route in ADDED and not getattr(native, 'own', None):
            (_, kind, body), (status, native_kind, native_body) = reference, native
            if module['media'](kind) == module['media'](native_kind) == 'application/json':
                native = (
                    status,
                    native_kind,
                    json.dumps(without_added(route, json.loads(body), json.loads(native_body))).encode(),
                )
        return record(tally, label, reference, native, compare)

    module['Tally'].record = known


def hosted(module):
    compare = module['Tally'].compare

    def known(tally, label, reference, native):
        if label.startswith('session') and reference.kind() == native.kind() == 'application/json':
            native.body = json.dumps(
                without_added('/api/session', json.loads(reference.body), json.loads(native.body))
            ).encode()
        return compare(tally, label, reference, native)

    module['Tally'].compare = known


def assistant(module):
    compare = module['Tally'].compare

    def known(tally, label, reference, native, own=None):
        # The pendant's status, as the tool passes it on: [[text, {the status}], ...].
        if ' status ' in label:
            try:
                native[0][1] = without_added('/api/status', reference[0][1], native[0][1])
            except (IndexError, KeyError, TypeError):
                pass  # a refusal
        # After 0.8.1: before an action that may move the machine, the status is read for the moment it gives back.
        # Where that is refused, the refusal is the answer and the action is not sent.
        if ' pendant_' in label and reference[1] and native[1] and native[1][0][:2] == ['GET', '/api/status']:
            if reference[1][0][0] == 'POST':
                refused = len(native[1]) == 1 and native[0] == reference[0]
                native[1] = reference[1] if refused else native[1][1:]
        return compare(tally, label, reference, native, own)

    module['Tally'].compare = known


KNOWN = {'server_route_parity.py': workstation, 'web_route_parity.py': hosted, 'mcp_remote_parity.py': assistant}


def main():
    script = Path(sys.argv[1]).resolve()
    sys.argv = sys.argv[1:]
    sys.path.insert(0, str(script.parent))
    module = runpy.run_path(str(script), run_name='reference_comparison')
    KNOWN[script.name](module)
    result = module['main']()
    return asyncio.run(result) if asyncio.iscoroutine(result) else result


if __name__ == '__main__':
    raise SystemExit(main())
