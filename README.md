# My Demon Stats

My Demon Stats displays every demon you have completed, ranked from the hardest to the easiest using GDDL tiers and Integrated Demonlist placements. It highlights your Hardest demon and calculates your Usual Skill from your five hardest completions, giving a clear picture of your usual skill level.

By **XZeylor Games**.

## Features

- Every demon you have completed, ranked from the hardest to the easiest.
- Integrated Demonlist levels first, ordered by placement, with their exact decimal GDDL tier shown next to the placement; all other demons ordered by exact decimal GDDL tier, highest first. Only rated demons are shown: unrated levels never appear in the ranking.
- Official demons included: Clubstep, Theory of Everything 2 and Deadlocked.
- **Hardest** and **Usual Skill** (exact decimal ratings of your five hardest completions, divided by five).
- Search by level name and open any level directly from the ranking.
- Rank shown next to a level name: green for a completed demon, red for the rank a demon would take if you finished it. Tap the rank to jump to that place in your ranking.
- Progressive background preloading after the game opens, step-by-step hardest-first loading, and a persistent on-device cache for fast repeat visits.

## Building

Requires the [Geode SDK](https://docs.geode-sdk.org/). Supported platforms: Windows, macOS, iOS, Android 64-bit and Android 32-bit (Geometry Dash 2.2091, Geode 6.2.0). The GitHub Actions workflow in `.github/workflows/multi-platform.yml` builds every platform and combines them into a single `.geode` file.

## Data sources

- [Integrated Demonlist](https://aredl.net/) placements (AREDL, All Rated Extreme Demons List, `api.aredl.net/v2/api/aredl/levels`)
- [GDDL](https://gdladder.com/) (`gdladder.com/api`)

Completed demons are detected locally from your own game data.
