# Privacy

What Nightcap stores and what it connects to.

- **Your sign-in stays on your computer**, in your own user folder
  (`~/.local/share/nightcap/`, readable only by you), or in your desktop
  keyring if you turn on `auth.keyring`. Nightcap has no servers and no account of its own.
- **Roblox** is downloaded from Roblox's own servers, and the game talks to
  Roblox the same way it does on a Mac. Roblox's crash handler runs but has no
  network, so its crash reports stay in `~/Library/Logs/Roblox/crashes/`.
- **Roblox updates** are checked with Roblox each time the launcher opens,
  when a game started from it closes, and when the game starts without it.
  Nothing is checked while you play. An installed Roblox Studio is checked when
  the launcher opens and when Studio closes.
  `updates.automatic: false` keeps the check but waits for you to press
  Download.
- **Nightcap's own updates** are looked up on GitHub's public releases
  (`api.github.com`) when the launcher opens, when a game started from it
  closes, and whenever you press Check now. The request carries no sign-in. An
  AppImage installs a new release by itself unless
  `updates.nightcap_automatic` is `false`; other installs download nothing
  until you press Update.
- **Discord** shows the game you're playing, if Discord is open. Game names and
  icons come from Roblox's public website, as do the images a game names for
  its own status. `integrations.discord_rpc.enabled: false` turns it off.
- **Past servers** are kept on this machine only, in
  `~/.local/state/nightcap/servers.json` (mode 0600), with a private server's
  link or access code so Rejoin can get back in, and the server's city when
  Server location found it. The time you spend in each game is kept in
  `~/.local/state/nightcap/play_time.json` (mode 0600); `launcher.play_time:
  false` stops counting it. `launcher.server_history: 0` keeps neither and
  empties both files. Clear history empties both at once; its Undo works from a copy held
  in the launcher's memory until you dismiss it or the launcher closes. While the launcher shows them, it
  fetches game names and icons from Roblox's public website and image CDN, through your configured
  proxy, without your sign-in. Each icon is shrunk to 128×128 pixels, kept in `~/.cache/nightcap/thumbnails` and fetched again after 7 days;
  icons of games no longer listed are deleted.
- **Rejoining a public server** first sends its place and server ID to Roblox's
  join service (`gamejoin.roblox.com`) with your Roblox sign-in, through your
  configured proxy, to see whether it is still running.
  `launcher.check_servers: false` turns this off.
- **Copied server links** and Discord's join button open a page on
  `coderdayton.github.io` that hands the server to Roblox. The place and server
  ID come after the link's `#`, which a browser never sends. A private server's
  copied link goes to roblox.com with its link code, never an access code.
- **Private server share links** (`roblox.com/share?code=…&type=Server`) name
  no game, so pressing Join on one sends the link's code to Roblox's share-link
  API (`apis.roblox.com`) with your Roblox sign-in, as roblox.com does in a
  browser, then looks up the game on Roblox's public website without it. Both go
  through your configured proxy. The sign-in is read for that request only. For
  this, the launcher sends it to these two Roblox services and no other host.
- **Studio's Home and Experiences pages** read your experiences and your groups'
  from Roblox's develop API (`develop.roblox.com`) with Studio's own sign-in,
  including the published places Studio opened last. Without the sign-in, they
  look up pictures on Roblox's public website and image CDN, and the player,
  visit, favorite and vote counts of public experiences. All of it goes through
  your configured proxy, when either page is shown and when you return to it.
  Pictures are kept in `~/.cache/nightcap/thumbnails/studio` and fetched again
  after 7 days. Roblox's last lists and numbers are kept beside them, so the
  pages have something to show at launch; they are removed once Studio is signed
  out. Recent places and place files are read from Studio's preferences on this
  machine.
- **Server location** in the overlay is off by default. When on, it downloads
  Nightcap's list of measured Roblox servers from GitHub once a day and a
  community list once a week, and finds the server in them, so no address is
  sent. For a server on neither, it looks up the city with `ipinfo.io`. Both go through your configured proxy.
  `ipinfo.io` results are cached on disk by /24 network for 7 days, so a
  server seen recently is not looked up again, and logs show addresses only
  to /24 (`203.0.113.x`).
- **Ping** in the overlay is off by default. When on, it sends one STUN request
  a second to Roblox's STUN server beside the game server you are connected
  to, directly rather than through the proxy, as the game's own traffic goes.
  The Roblox client sends its own STUN requests to the same servers.
- **Camera** is off. The microphone is only used when a game asks for voice
  chat; `audio.input_device: disabled` blocks it.
- **Crash reports** are saved to `~/.local/state/nightcap/support/` with your
  folder names and links removed, and are never uploaded. Share one only if
  you choose to.
