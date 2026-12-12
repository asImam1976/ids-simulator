# Offline licences and the station register

For barracks and schools with no internet. Each PC gets a **station ID** from its own machine ID;
the site's licence issuer signs one **licence file** listing the site's stations; the same file is
copied to every station, and each station checks it with the issuer's **public key**. Nothing goes
online, ever.

**Off by default.** Until a site sets a policy, stations behave exactly as before. The licence
state is still worked out and shown to the instructor, so a site can set up licences and check them
before it switches anything on.

## Who holds what

| Who | Holds | Notes |
|---|---|---|
| Licence issuer (the Nigerian Army simulator administrator) | `issuer.key` (secret) and `issuer.pub` | on one offline PC, backed up; never copied to stations |
| Every station | `issuer_XXXXXXXX.pub`, `licence.json`, optional `policy.json` in `data/licence/` | the same three files on every PC of the site |

Signatures are EdDSA (Curve25519 with BLAKE2b, from the bundled Monocypher library). The licence
text is signed exactly as written, so changing a date or adding a station breaks the signature.

## Setting up a site

1. **Issuer, once:** `ids_licence keygen --out issuer` writes `issuer/issuer.key` and
   `issuer/issuer.pub`. Keep the `.key` file safe; anyone with it can issue licences.
2. **Each station:** `ids_licence request --name "Rig 3" --role station --site "Kaduna"` writes
   `station_XXXX-XXXX-XXXX-XXXX.req.json`. Bring all request files to the issuer (USB stick or a
   shared folder). `ids_licence id` prints just the station ID.
3. **Issuer:** sign one licence for the site:
   ```
   ids_licence issue --key issuer/issuer.key --id NA-2026-001 --to "Nigerian Army" --site "Kaduna"
                     --expires 2027-12-31 --grace 30 --max 20
                     --request rig1.req.json --request rig2.req.json --request instructor.req.json
                     --out licence.json
   ```
   `--station ID:NAME[:ROLE]` adds a station by its ID without a request file. `--station
   '*:Any station'` licenses every PC of the site (no station list).
4. **Each station:** install the key and the licence:
   ```
   ids_licence trust issuer.pub
   ids_licence install licence.json
   ids_licence status
   ```
5. **Choose the policy** on each station when ready:
   `ids_licence policy warn --contact "Simulator admin, ext 2214"` or `ids_licence policy block`.

The Windows Start menu has **Station ID and licence** (`ids_licence status`).

## Policy: what an unlicensed station does

| `policy.json` mode | Effect |
|---|---|
| `off` (default, or no file) | nothing shown; the station runs |
| `warn` | the station runs, with a banner ("UNLICENSED STATION - ..." or "Licence expired: N days of grace left") |
| `block` | the driver station shows the reason and the station ID and closes; `ids_headless --serve` refuses to start |

Only network stations (`ids_headless --serve` or with `--instructor-port`) and the driver station
check; test runs and the command-line tools never do. "Usable" states are *valid* and *grace*
(after the expiry date, for `grace_days`). Not usable: *expired*, *station_not_listed*,
*bad_signature*, *missing*, and *clock_turned_back* (the PC's date is more than a day earlier than
a date it has already seen; set the clock right).

## Managing stations (the station register)

The licence file is the register: it lists each station's ID, name and role. Every change is a
re-issue with a higher **serial** number, copied to all stations:

```
ids_licence add    --licence licence.json --key issuer/issuer.key --request rig7.req.json --out licence.json
ids_licence remove --licence licence.json --key issuer/issuer.key --station 1A2B-3C4D-5E6F-7A8B --out licence.json
ids_licence renew  --licence licence.json --key issuer/issuer.key --expires 2028-12-31 --out licence.json
ids_licence show licence.json
```

`install` refuses to replace a licence with an older serial of the same licence, so a station
cannot be moved back to a list it was removed from by copying an old file.

The **instructor station** shows, for each connected station, a line under the lesson with its
station ID, computer name, licence state and expiry, and screen language (from the station's
`info` reply, field `station`). A station whose licence is not valid shows in orange (grace) or red.

## Where the files go

Stations look in `data/licence/` first, then `%ProgramData%\IDS-Simulator\licence` (Windows) or
`/etc/ids-simulator/licence` (Ubuntu). The installer ships only a README in `data/licence/`, so
upgrades never overwrite a site's licence, key or policy. On Ubuntu the data folder is the shared
workspace `/var/lib/ids-simulator/data`, or use `/etc/ids-simulator/licence` (as root).

## Limits

This is licence *management* for an organisation's own fleet, not copy protection: anyone with
administrator rights on a station can change its policy or its trusted key. The station ID comes
from the OS machine ID, so reinstalling Windows or cloning a disk image changes it (send a new
request); copying one disk image to many PCs gives them all the same ID until each image is
generalised (Sysprep on Windows, a new `/etc/machine-id` on Ubuntu).
