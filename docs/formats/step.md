# STEP / IGES (`.step`, `.stp`, `.igs`, `.iges`)

Source: [`StepRender.cpp`](../../src/formats/step/StepRender.cpp), [`StepRender.h`](../../src/formats/step/StepRender.h), [`earcut.hpp`](../../src/formats/step/earcut.hpp)

## STEP

1. **Read**: `StepTess::build` finds where each `#n = ...` statement starts. Statements are only parsed when something needs them.
2. **Put together**: `StepTess::assemble` follows the assembly (`SHAPE_REPRESENTATION_RELATIONSHIP`, with or without a transformation, and `MAPPED_ITEM`), converts each part's unit to millimetres and finds colours (`STYLED_ITEM`).
3. **Triangles**: `tessFace` handles planes, cylinders, cones, spheres, tori, B-splines, extruded, revolved and offset surfaces. `earcut` fills the outline, `roundOut` swaps long triangles for rounder ones, and curved faces are split until they follow the surface.
4. **Drawn** by [`src/formats/model`](model.md). A file with edges but no faces is drawn as lines.

Limits: 2 million triangles, 200,000 placed parts, 32 levels of assembly, 8 seconds. A pane cut short says "only partly shown".

## IGES

Read into a mesh, or lines when there are no solids, and drawn by `Model3DRender`. Assemblies and colours are not read.
