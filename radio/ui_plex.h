#pragma once
#include <lvgl.h>
#include "player.h"

void plexPageBuild(lv_obj_t *page);
void plexPageShown(bool shown);
void plexPageUpdate(const Playing &own);
