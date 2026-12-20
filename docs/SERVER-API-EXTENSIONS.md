# VDO.Ninja server API extensions

The plugin uses the self-hosted room page at `https://atheists.co.za/guest/room/`.
Upstream VDO.Ninja has no remote API action for Rename or Hide. These two actions
were added to that server's `lib.js`.

## Files changed on the server

Server path: `/public_html/guest/room/` (FTP root is the account home folder).

| File | Change |
| --- | --- |
| `lib.js` | Two new branches in `targetGuest`, after the `setslot` branch (action 28) and before `startRoomTimer`. |
| `index.html` | `lib.js?ver=1294` changed to `lib.js?ver=1295`, so browsers load the new script. |

Original files are kept on the server:

- `lib.js.bak-20261217`
- `index.html.bak-20261217`

To undo the change, copy the `.bak` files back over `lib.js` and `index.html`.

## New actions

| Action | Other accepted names | Number | Value | Effect |
| --- | --- | --- | --- | --- |
| `label` | `rename`, `setLabel` | 29 | New label, or `null`/`false` to clear | Finds the guest in `session.rpcs` by stream ID, sets `label`, updates `label_<uuid>`, sends the `changeLabel` request to the guest, and sends a details update to the API. Percent-encoded values are decoded. |
| `hide` | `hideGuest` | 30 | `true` hides, `false` shows, other values toggle | Finds the guest's `hide-guest` control and calls the page's own `remoteHideVideo` when the state differs. |

Examples:

- `https://api.vdo.ninja/<key>/label/<streamId>/New%20Name`
- `https://api.vdo.ninja/<key>/hide/<streamId>/true`

The existing `setslot`, `soloVideo`, `layout`, `mic`, `video`, `hangup` and
`addScene` actions are unchanged. The patch only adds branches, so existing
mixer and director behavior stays the same.

## Check after a VDO.Ninja upgrade

A new VDO.Ninja release overwrites `lib.js` and `index.html`. After an upgrade,
re-apply the two branches and bump the `lib.js` version in `index.html` again.
Without the patch, the plugin still works, but Rename and Hide do nothing and
log an API error.
