# **SOURCE_NAME**

**SOURCE_DESCRIPTION**

Webapps for the Spotify Car Thing running [bridgething](https://bridgething.com).

## First run

1. Push this repo to `https://github.com/JohnnySn0w/sseed-presence`.
2. In **Settings > Pages**, set the source to **Deploy from a branch**, branch `gh-pages`, folder `/ (root)`.

The catalog is published to `https://johnnysn0w.github.io/sseed-presence/catalog.v1.json`, which can be submitted to <bridgething.com/apps>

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

## Ship

```sh
bun run bump presence patch -m "Fix the wind direction arrow"
git commit -am "presence: fix the wind direction arrow" && git push
```

Pushing to main builds the apps and regenerates the catalog.

## Agent skill

The agent skill directory is not included in this public snapshot.

```sh
bun run skills           # refresh it from the published create-bridgething
bun run skills --check   # check whether it is behind
```
