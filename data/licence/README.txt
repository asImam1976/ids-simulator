IDS Simulator - offline licence folder (docs/LICENSING.md)

This folder holds, on each station:
  issuer_XXXXXXXX.pub   the licence issuer's public key  (ids_licence trust issuer.pub)
  licence.json          the site's signed licence        (ids_licence install licence.json)
  policy.json           what to do without a valid licence: off (default), warn or block
                        (ids_licence policy warn --contact "Simulator admin")

None of these files ship with the simulator, so upgrades never overwrite them. Never copy the
issuer's secret key (issuer.key) to a station.
