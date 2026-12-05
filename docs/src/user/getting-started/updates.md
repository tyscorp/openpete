# Updates

The launcher's game page shows an update chip at its top-right corner. The
chip tells you when a newer OpenPete release is out; OpenPete never
downloads or installs anything itself.

## What the chip shows

| Chip | Meaning | Clicking it |
| --- | --- | --- |
| **Check for updates** | No check has run yet | Checks now |
| **Checking for updates...** | A check is running | Nothing |
| **Up to date (v0.5.0)** | The last check found no newer release; the version is the one you are running | Checks again |
| **Update available (v0.5.1)** | A newer release is out; the version is the newest one | Opens [openpete.com](https://openpete.com), where the download is |
| **Failed to check for updates** | The last check could not reach the server, or the answer was not a version | Checks again |

A found update keeps showing on later launches until you run that version
or a newer one. A check that runs while it shows never hides it, even when
the check fails.

The chip appears only in release packages. A build you compiled yourself
and a test build show no chip and never check.

## What a check sends

A check is one HTTPS request for `https://openpete.pages.dev/api/latest`,
which answers with the newest version number. The request carries the
header `User-Agent: openpete/<version>` and nothing else about your
computer, your games or your settings. Like any web request, it shows the
server your IP address.

## Settings

| Setting | Values | Default |
| --- | --- | --- |
| Update check | `--update-check 1` or `0` <!-- id: knob:update_check home -->; `update_check` in the config file | {{ default("knob:update_check") }} <!-- id: knob:update_check -->: the chip shows |
| Automatic check | `--update-auto-check 1` or `0` <!-- id: knob:update_auto_check home -->; `update_auto_check` in the config file | {{ default("knob:update_auto_check") }} <!-- id: knob:update_auto_check -->: checks when the launcher opens |
| Interval | `--update-check-interval` with `launch`, `daily` or `weekly` <!-- id: knob:update_check_interval home -->; `update_check_interval` in the config file | {{ default("knob:update_check_interval") }} <!-- id: knob:update_check_interval --> |

- `update_check = false` hides the chip and makes no request. The two
  settings below it are then ignored.
- `update_auto_check = false` checks only when you click the chip. The
  interval is then ignored.
- The interval counts from the last check. `launch` checks every time the
  launcher opens, which includes every return from a game to the launcher.

The time of the last check, its result and the newest version it found are
kept in `update-check.toml` ([File locations](../help/file-locations.md)).
Deleting it makes the next launch check again.
