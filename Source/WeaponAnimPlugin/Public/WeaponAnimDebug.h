// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"

/**
 * Compile-time switch of every debug-only feature of this plugin.
 *
 * Debug code is wrapped in WEAPONANIM_DEBUG instead of a bare WITH_EDITOR / ENABLE_DRAW_DEBUG, so
 * the policy lives in exactly one place: a debug feature exists in editor builds only and nothing
 * of it reaches a packaged game (Development game builds included).
 *
 * Rules for every debug feature:
 * - Gate the implementation and the non-reflected state with this macro.
 * - Reflected declarations (UFUNCTION / UPROPERTY) stay outside it. UHT rejects unknown
 *   preprocessor blocks around them, and a BlueprintCallable entry point that disappears in
 *   packaged builds breaks every Blueprint calling it; give such an entry point an empty body
 *   instead, so calling it is simply a no-op outside the editor.
 */
#define WEAPONANIM_DEBUG WITH_EDITOR
