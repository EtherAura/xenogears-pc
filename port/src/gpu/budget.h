#ifndef GPU_BUDGET_H
#define GPU_BUDGET_H

/* hiresSetGpuBudget accepts this choice as well as 0 (off) and 1..50 ms.
 * hiresGpuBudget returns the effective milliseconds used by the renderer. */
enum { HIRES_GPU_BUDGET_AUTO = -1 };
int hiresGpuBudgetChoice(void);

#endif
