#ifndef PORT_GPU_GEAR_CONTACT_H
#define PORT_GPU_GEAR_CONTACT_H

/* The field submits each Gear before registering the scene. Keep only the
 * floor clearance and the footprint of the low vertices on either side of
 * the skeleton. A foot can be split across several meshes (heel and toe in
 * Aveh), so no bone ID or single pivot represents a plant. Room units. */
typedef struct {
    float gap, left, right, back, front;
    int points, seen;
} GearSole;

static inline void gearSolePoint(GearSole* sole, float x, float gap, float z, float height) {
    if (!sole->seen || gap < sole->gap) sole->gap = gap;
    sole->seen = 1;
    if (gap > height * 0.08f) return;
    if (!sole->points || x < sole->left) sole->left = x;
    if (!sole->points || x > sole->right) sole->right = x;
    if (!sole->points || z < sole->back) sole->back = z;
    if (!sole->points || z > sole->front) sole->front = z;
    sole->points++;
}

int sceneGearSand(void);
void sceneGearFeet(unsigned slot, unsigned model, const int root[3], int ground, float height, const GearSole soles[2]);

#endif
