// ids_viewer - rendering of imported road networks (lane surfaces and markings baked into one mesh).
#pragma once
#include "ids/terrain.h"
#include "raylib.h"

// Region and grid step for the ground mesh: the map bounds for imported networks (step chosen so
// the mesh stays around 200k cells), otherwise the training-ground default box.
void groundMeshRegion(const ids::Terrain& t, double& x0, double& x1, double& y0, double& y1, double& step);

// Static model of all road strips (coloured by surface) and their lane markings. Returns false
// (and leaves `out` untouched) when the map has no imported roads.
bool buildRoadModel(const ids::Terrain& t, Color (*surfaceColor)(ids::Surface, bool), Model& out);
