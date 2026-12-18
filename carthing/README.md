# Car Thing apps

SSEED Presence includes a display app and a microphone publisher for the
Spotify Car Thing running [bridgething](https://bridgething.com).

## First run

Run these commands from the repository root.

```sh
cd carthing
bun install --frozen-lockfile
bun run check
```

## Develop

```sh
bun run dev            # develop the app against a connected bridgething instance
bun run dev:device     # show the dev server on the car thing screen
bun run push           # build and install to the device
bun run check          # ensure the catalog is valid
```

With more than one app in `apps/` your commands must specify which one: `bun run dev presence`.

Screenshot for the store listing:

```sh
bun run shot presence            # grabs what is on the screen
bun run shot presence --replace  # overwrite
```

## Add another app

```sh
bun run new weather                 # a webapp
bun run new dashboard --extension   # a webapp plus a desktop-side Deno process
bun run new home --launcher         # a replacement home screen
bun run new hud --overlay           # a system overlay drawn over every webapp
```

## Version and publish a catalog

```sh
bun run bump presence patch -m "Fix the wind direction arrow"
```

The bundled publishing workflow runs when `carthing/` is the root of its
own repository. Set `homepage` and `base_url` in [source.json](source.json)
for that repository and its Pages site. Update `homepage` and `source` in
the [Presence catalog](apps/presence/catalog.json) and the
[microphone publisher catalog](apps/mic-publisher/catalog.json) before configuring
GitHub Pages and publishing.

## Agent skill

The agent skill directory is not included in this public snapshot.

```sh
bun run skills           # refresh it from the published create-bridgething
bun run skills --check   # check whether it is behind
```
