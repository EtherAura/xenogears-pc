#ifndef PORT_GPU_SPLIT_H
#define PORT_GPU_SPLIT_H

#include <stdint.h>

/* A comparison on the display only. The place is a share of the visible picture. */
typedef enum { SPLIT_OFF, SPLIT_LINE, SPLIT_OLD } SplitView;

SplitView splitView(void);
void splitSetView(SplitView view);
double splitPlace(void);
void splitSetPlace(double place);
SplitView splitParse(const char* text, double* place);

/* Rectangles are x, y, width, height. No visible column gives -1. */
int splitColumn(const int32_t dest[4], const int32_t clip[4], int targetW);
int splitInputColumn(int column, const int32_t dest[4], int inputW);
int splitThickness(int targetH);

#endif
