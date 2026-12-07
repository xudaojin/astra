# ==============================================================================
# Copyright 2026 The Waytous Authors. All Rights Reserved.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# @author  xudaojin
# @email   xudaojin@waytous.com
# @date    2026-12-08
# ==============================================================================
"""What the tool tests share about the resident daemon (docs/design/astra_tools.md 3.8).

A daemon outlives the command that started it -- that is the point of it -- so a test
file that touches one stops the daemons of its own domains when it is done: a test run
must not leave a resident process behind. The domains are per file, so a stop cannot
disturb a file ctest runs at the same time.
"""

import json
import subprocess
import time


def stop_daemons(tool, env, domains, timeout=120):
    """Stop the daemon of each domain, and make sure it stays stopped.

    A domain without a daemon is not an error, and one stop is not always enough: a
    daemon that a test started a moment ago is not visible yet (its socket exists only
    once it is bound), so the domain is asked again after a pause.
    """
    for domain in domains:
        for _ in range(4):
            subprocess.run([tool, "daemon", "stop", "--domain-id", str(domain)],
                           env=env, capture_output=True, text=True, timeout=timeout)
            time.sleep(0.25)
            if not daemon_state(tool, env, domain, timeout=timeout).get("running"):
                break


def daemon_state(tool, env, domain, timeout=120):
    """The document of astra daemon status --json for one domain, answered or not."""
    completed = subprocess.run(
        [tool, "daemon", "status", "--json", "--domain-id", str(domain)],
        env=env, capture_output=True, text=True, timeout=timeout)
    try:
        return json.loads(completed.stdout)
    except ValueError:
        return {"running": False,
                "stdout": completed.stdout,
                "stderr": completed.stderr}
