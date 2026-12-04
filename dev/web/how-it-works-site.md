# “How it works” on the docs site

Lead each chapter with a diagram or live widget, then give the precise statement. Widgets run the shipping C++ planner. Keep the widget colors for deletes, typed text, movement and optimal paths consistent with the walkthrough. [Chapters](../../doc-src/how-it-works/) · [Widget palette](../../web/docs/src/styles/how-it-works.css) · [Walkthrough palette](../../anim/dp-walkthrough/scene.py)

## Local development

Use the Emscripten release in `.emscripten-version`, CMake, Ninja and Bun. From the repository root, build and smoke-test the site, then start the development server.

```sh
scripts/build-docs-site.sh
cd web/docs
bun run dev
```

The [smoke test](../../scripts/smoke-planner-wasm.ts) calls all four exports in Bun with a supplied Wasm binary. When changing the browser loader or deployment base, also open a widget under that base and interact with it. A missing module renders an availability message, which a successful static build can miss. [Browser loader](../../web/docs/src/scripts/planner.ts)

## Planner input

Normalize text before rendering it. Planner offsets count bytes, so a different string in the textarea and the displayed plan can put a highlight on the wrong character. Direct callers of the Wasm exports also need bounded, sanitized input because an unsupported character lookup can abort the module. [Wasm exports](../../src/Wasm/PlannerExports.cpp)

## Navigation

After adding a chapter, check both the Guide and How it works sidebars in the built site. Starlight's glob loader records root-relative paths. A Guide directory of `.` previously left the entire group empty. [Sidebar configuration](../../web/docs/astro.config.mjs)
