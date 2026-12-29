#!/usr/bin/env python3
"""Check the PC frame hooks in both engines, without a build or a disc.

    python tools/test_photo_hooks.py

Each group is one call with any guard or continuation on adjacent lines.
Remove each of those lines in memory in turn and require the check to fail.
"""

from __future__ import annotations

import re

from fork_engine import resolve, strip_comments
from xgrun import ROOT, Checks


def room(enhanced: bool) -> list[str]:
    return [
        ("if (!pcFieldOffTick() && !pcFieldHeld)\n" if enhanced else "") + "pcPhotoPoint(PC_PHOTO_ROOM);",
        "portFieldSweepFrame();",
        "looking = updateFieldEntitiesForView(&gameCamera, &gameProjection, &photoAt);" if enhanced else "updateAllEntities();",
        "updateScreenEffectSlots(pCurrentFieldRenderingContext->m80D4_uiOT, g_frameOddOrEven);",
        "if (!pcPhotoDrawing())\nrenderCompass();",
        "renderObjects();",
        "pcPhotoFieldHide();",
        "pcPhotoFieldPose();",
        "renderChars(looking || pcFieldDrawPrecise ? &gameProjection : NULL, looking == FIRST_PERSON_VIEW);" if enhanced else "renderChars();",
        "renderMechasInField();",
        "PC_ONLY(pcPhotoFieldShown());",
        "if (!pcPhotoDrawing())\naddDialogWindowsToOT(pCurrentFieldRenderingContext->m80D4_uiOT, g_frameOddOrEven);",
        *(["pcEyeProjection = fieldSceneState.m1E4_projectionMatrix;", "fieldSceneState.m1E4_projectionMatrix = gameProjection;"] if enhanced else []),
        "PutDispEnv(&pCurrentFieldRenderingContext->mB8_displayEnv);",
        *(["pcFieldSceneDepth(looking, &photoAt);"] if enhanced else []),
        "pcDrawSceneOTag(&pCurrentFieldRenderingContext->m80D4_uiOT[7],\n"
        "g_updateAllEntitiesSub2Var0 == 0 ? &pCurrentFieldRenderingContext->m80D4_uiOT[6] : NULL);",
        "pcInterpolationFrameEnd();",
        "gtePrecisionEndDraw();",
        "pcPhotoDrawn(&fieldRenderContext[g_frameOddOrEven ^ 1].mB8_displayEnv);",
        "do {",
    ]


def room_camera(enhanced: bool) -> list[str]:
    calls = [
        "if (gameProjection && pcFirstPersonWanted() && pcFirstPersonView(&lookEye, &lookAt, &spriteHeading, firstPersonPlayerControl()))\n"
        "looking = FIRST_PERSON_VIEW;",
        "pcFieldCamera(&eye, &at);",
        "pcFieldDrawRecord(&eye, &at);",
        "if (gameProjection && pcPhotoDrawing()) {",
        "if (!looking) {\ns32 drawn = pcFieldDrawIndex();\n"
        "lookEye = drawn < 0 ? eye : pcDrawCam[drawn].eye;\nlookAt = drawn < 0 ? at : pcDrawCam[drawn].at;",
        "if (pcPhotoFieldView(&lookEye, &lookAt, 1)) {\n"
        "spriteHeading = ratan2(lookAt.vz - lookEye.vz, lookAt.vx - lookEye.vx) - 0x400;\n"
        "*photoAt = lookAt;\nlooking = PHOTO_VIEW;",
        "pcFieldDrawPrecise = gameProjection && !looking && pcFieldDrawView(&pcDrawView);",
        "lookAtDivided(&fieldSceneState.m110_cameraMatrix, &lookEye, &lookAt, &fieldSceneState.m20_cameraUp);",
    ] if enhanced else [
        "lookAtDivided(&g_cameraMatrix2, &eye, &at, &fieldSceneState.m20_cameraUp);",
        "looking = pcPhotoDrawing() && pcPhotoFieldView(&eye, &at, 0);\nif (looking) {\n"
        "lookAtDivided(&fieldSceneState.m110_cameraMatrix, &eye, &at, &fieldSceneState.m20_cameraUp);\n"
        "fieldSceneState.m10E_cameraTan = ratan2(at.vz - eye.vz, at.vx - eye.vx) - 0x400;",
    ]
    heading = "spriteHeading" if enhanced else "fieldSceneState.m10E_cameraTan"
    return calls + [
        "setProjectionMatrixForField();",
        "if (flags & 0x100000) continue;\nint onGameCamera = (flags & 0x600) != 0x200;"
        if enhanced else "int onGameCamera = (flags & 0x600) != 0x200;\nif (!(flags & 0x100000) && (onGameCamera || looking)) {",
        "if (onGameCamera && !(se->m0_fieldScriptFlags & 0x8000)) {",
        "if (renderCharsDisabled == 0 && (onGameCamera || (looking && fieldSceneState.m290_actorArray[i].m4_pVramSpriteSheet))) {"
        if enhanced else "if (renderCharsDisabled == 0 && (onGameCamera || fieldSceneState.m290_actorArray[i].m4_pVramSpriteSheet)) {",
        "setSpriteActorAngle(fieldSceneState.m290_actorArray[i].m4_pVramSpriteSheet,\n"
        f"{heading} + fieldSceneState.m290_actorArray[i].m4C_scriptEntity->m108_rotation3);",
    ]


def room_depth(enhanced: bool) -> list[str]:
    return [
        "MATRIX* m = looking == PHOTO_VIEW ? &pcEyeProjection : &fieldSceneState.m1E4_projectionMatrix;",
        "const VECTOR* at = looking == PHOTO_VIEW ? photoAt : &fieldSceneState.m10_cameraAt;",
        "s32 focus = looking == FIRST_PERSON_VIEW ? PC_SCENE_FOCUS_CENTRE",
        "if (pcPhotoFieldPainted()) {",
        "pcSceneSpeaker(looking == FIRST_PERSON_VIEW ? 0 : pcDialogSpeakerDepth(m));",
        "4 << gDepthDivider, &pCurrentFieldRenderingContext->m80D4_uiOT[6], focus, picture);",
    ]


def room_gears(enhanced: bool) -> list[str]:
    """A turn comes after the scripts placed the Gears and before their bones are built."""
    return [
        "updateMechasPosForField();",
        "PC_ONLY(pcPhotoFieldGears());\n"
        "renderMechas(&fieldSceneState.m1E4_projectionMatrix, op9DVar1.m98_mechaFieldArgs2, pCurrentFieldRenderingContext->mCC_OT, g_frameOddOrEven,"
        + ("" if enhanced else " 1);"),
    ]


def battle(enhanced: bool) -> list[str]:
    return [
        "if (battleRenderCount == 0)\npcPhotoPoint(PC_PHOTO_BATTLE);",
        "battlePreviewBeginFrame();",
        "battleRenderCount++;",
        "pcBattleCameraStep(battleCameraMode, currentBattleConfig.m2_arenaId);",
        *(["pcBattle60SceneBegin();"] if enhanced else []),
        "renderBattleScene();",
        "PC_ONLY(pcPhotoBattleGears());\n"
        "renderMechasBattle(&battleCameraBlock.m20_renderingMatrix, &battleBssBlock.m8CE4_matrix800CCB94, characterRenderingOT, battleBssBlock.m8C84_oddOrEven);",
        "uploadCharacterSprites();",
        "execSpritesCallbacksList1();\npcPhotoBattleShown();",
        "if (pcBattleCameraEnd(&battleCameraBlock.m20_renderingMatrix)) {",
        "if (!pcPhotoDrawing()) {\ndrawBattleFromModes();",
        *(["pcBattleSceneSave();", "pcBattle60SceneEnd();"] if enhanced else []),
        ("if (!pcPhotoDrawing()) {\n" if enhanced else "") + "battleUpdateInputs(0);",
        "while (--spriteCallback2Var4 != -1) {\nbattleUpdateInputs(1);",
        "PutDispEnv(&battleBssBlock.m8C50_currentRenderStruct->m5C_dispEnv);",
        "shapeTransfert();",
        "pcPhotoBattleTrim();",
        *(["pcBattleSceneDepth();"] if enhanced else []),
        "pcDrawSceneOTag(&battleBssBlock.m8C50_currentRenderStruct->m70_ot[0xFFF], &battleBssBlock.m8C50_currentRenderStruct->m70_ot[2]);",
        "pcInterpolationFrameEnd();",
        "battlePreviewEndFrame();",
        "if (battleRenderCount == 1 && pcPhotoDrawing()) {\n"
        "s32 other = battleBssBlock.m8C50_currentRenderStruct == &battleBssBlock.mB70_renderStructs[0];\n"
        "pcPhotoDrawn(&battleBssBlock.mB70_renderStructs[other].m5C_dispEnv);",
        "battleLoadFileFrom0xC();",
        "battleRenderCount--;",
    ]


def battle_sprite(enhanced: bool) -> list[str]:
    return [
        "if (battleSpritesDisabled == 0) {\nactor = arg0->m4_data;\nif (battlePreviewHide(actor)) return;",
        "if (pcPhotoBattleHide(actor)) return;",
        "renderSpriteActor(actor, &characterRenderingOT[ot]);",
    ]


def battle_cursor(enhanced: bool) -> list[str]:
    return [
        "if (pcPhotoDrawing()) return;",
        "cursor = arg0->m4_data;",
        "renderCustomPolyBuffer(cursor->m64_customPolySubBuffer, cursor->m5C_buffer[battleBssBlock.m8C84_oddOrEven], characterRenderingOT, 0, 0, 0);",
    ]


def battle_models(enhanced: bool) -> list[str]:
    return [
        "iterations = 0;",
        "refreshAttachedMechaTransforms_battle(battleMechas);",
        *(["pcBattle60SceneAfterStep();"] if enhanced else []),
        "pcPhotoBattleFigures();",
        "SetColorMatrix(battle800d2fc0);",
        "submitMechaForRendering_battle(battleMechas[i], pMatrix, pArgs, 1, battle800ccc5c, ot, oddOrEven);",
    ]


def world(enhanced: bool) -> list[str]:
    return [
        "pcSafePoint(PC_SAFE_WORLDMAP);",
        ("if (tick) {\n" if enhanced else "") +
        "while (loadWorldmapChunk() == 3) {\nVSync(0);\n}\nCdSync(1, worldmapStreamingCDSyncStatus);\n"
        "PC_ONLY(pcPhotoPoint(PC_PHOTO_WORLDMAP));",
        "rs = &worldmapRenderingStructs[0];",
        "clearShapeTransfertTableEntry(worldmapOddOrEven);\nPC_ONLY(pcPhotoWorldSprites());\nuploadCharacterSprites();",
        "callAllWorlmapObjects();",
        "decide = !pcPhotoDrawing();\n" + ("if (!tick) decide = 0;\n" if enhanced else "") + "if (decide) checkSoftReboot();",
        "PutDrawEnv(&pCurrentWorldmapRenderingStruct->m0_DrawEnv);\n" +
        ("if (!decide) {\n} else " if enhanced else "if (decide) {\n") +
        "if (gearSwitchDisabled == 0 && worldmapGearTogglePressed != 0 && worldmapFadeRunning == 0 && worldmapExitVar2 == 0 && worldmapExitVar0 == -1 &&",
        ("if (decide) {\n" if enhanced else "") +
        "if (worldmapFadeRunning == 0 && worldmapExitVar2 == 0 && continueWorldmapLoop != 0 && worldmapEncounterTriggered == 0 && (worldmapInput2_0 & 0x800)) {",
        "i = rollWorldmapRandomEncounter(&worldmapRadarPosition, gameState.m1930_fieldVarsBackup[0]);",
        "enterMenu();",
        "worldmapExitVar2 = 0;\n}\n}\nshapeTransfert();",
        "if (decide) {\nupdateWorldmapTexAnims1();",
        *(["pcWorldmapSceneDepth(pCurrentWorldmapRenderingStruct->m70_OT);"] if enhanced else []),
        "if (pcPhotoDrawing()) TermPrim(&pCurrentWorldmapRenderingStruct->m70_OT[0]);\n"
        "pcDrawSceneOTag(&pCurrentWorldmapRenderingStruct->m70_OT[0x3FF], &pCurrentWorldmapRenderingStruct->m70_OT[0]);\n"
        "pcInterpolationFrameEnd();\npcPhotoDrawn(&worldmapRenderingStructs[!worldmapOddOrEven].m5C_DispEnv);",
    ]


def world_ground(enhanced: bool) -> list[str]:
    return [
        "PcPhotoWorld photo;",
        *(["pcWm60RenderBegin();", "pcFirstPersonWorldAngles(&worldmapRotation);"] if enhanced else []),
        "setupWorldmapMatrix1(&worldmapCameraVector.m0_eye);",
        "PC_ONLY(pcPhotoWorldBegin(&photo));",
        "worldmapDrawSpriteActors();",
        "drawWorldmapTrackMarks();",
        "renderWorldmapModels();",
        "drawWorldmapClouds();",
        "if (pcPhotoDrawing()) {\n" + ("pcWmPhotoDepth();\n" if enhanced else "") +
        "pcPhotoWorldEnd(&photo);\n} else\nif (gameState.m1842_disableWorldmapMinimap == 0) {\nworldmapRenderMinimap();",
        *(["worldmapCameraVector = gameCamera;", "pcWm60RenderEnd();"] if enhanced else []),
    ]


def world_flight(enhanced: bool) -> list[str]:
    return [
        "PcPhotoWorld photo;",
        "setupWorldmapMatrix1(&worldmapCameraVector.m0_eye);",
        "setupWorldmapMatrix2(&worldmapCameraVector);",
        "PC_ONLY(pcPhotoWorldBegin(&photo));",
        "renderWorldmapModels();",
        "drawWorldmapClouds();",
        ("if (pcPhotoDrawing()) pcWmPhotoDepth();\n" if enhanced else "") + "PC_ONLY(pcPhotoWorldEnd(&photo));",
        *(["pcWm60RenderEnd();"] if enhanced else []),
    ]


def world_focus(enhanced: bool) -> list[str]:
    return ["pcWmEyeMatrix = worldmapMainMatrix2;", "pcWmEyeFrame = pcPhotoWorldFocus();"]


def world_models(enhanced: bool) -> list[str]:
    return [
        "if (pcFirstPersonActive() && worldMapGearMode >= 4 && i < 4 &&\n"
        "(!pcPhotoDrawing() || pcPhotoWorldFirstPersonHide(7))) continue;",
    ]


def world_first_person_sprite(enhanced: bool) -> list[str]:
    return [
        "if (!pcFirstPersonActive() || worldMapGearMode >= 4 || index < 1 || index > 6) return 1;",
        "if (pcPhotoDrawing()) return !pcPhotoWorldFirstPersonHide(index);",
    ]


# A function name, or (Original, Enhanced) when the two engines differ.
HOOKS = [
    ("field/f_80072140.c", "updateAndRenderField", room),
    ("field/f_80072140.c", ("updateAllEntities", "updateFieldEntitiesForView"), room_camera),
    ("field/f_80072140.c", (None, "pcFieldSceneDepth"), room_depth),
    ("field/f_80072140.c", "renderMechasInField", room_gears),
    ("battle/b_800BD1FC.c", "battleRender", battle),
    ("battle/b_800B7C28.c", "battleSpriteRender", battle_sprite),
    ("battle/b_800B7C28.c", "drawSpinningEnemySelectionCursor", battle_cursor),
    ("battle/b_800A8B0C.c", "renderMechasBattle", battle_models),
    ("worldmap/w_80070CFC.c", "worldmapMainLoop", world),
    ("worldmap/w_80070CFC.c", "worldmap_taskGround_update", world_ground),
    ("worldmap/w_80070CFC.c", (None, "pcWmPhotoDepth"), world_focus),
    ("worldmap/w_800834D0.c", (None, "renderWorldmapModels"), world_models),
    ("worldmap/w_800834D0.c", (None, "firstPersonDrawSprite"), world_first_person_sprite),
    ("worldmap/w_800736DC.c", "worldmap_taskScene_update", world_flight),
    ("worldmap/w_800736DC.c", "worldmap_taskSceneNoParticles_update", world_flight),
    ("worldmap/w_800736DC.c", "worldmap_taskSceneNoBillboards_update", world_flight),
]


def body(text: str, func: str) -> list[str]:
    """The function's PC code, one non-empty line at a time."""
    code = strip_comments(resolve(text))
    match = re.search(rf"^[\w *]+\b{re.escape(func)}\([^;]*?\) \{{\n(.*?)^\}}", code, re.M | re.S)
    return [line.strip() for line in match[1].splitlines() if line.strip()] if match else []


def hooks_missing(code: list[str], calls: list[str]) -> str | None:
    """Require each call once in order, with its guard still on that call."""
    end = 0
    for group in calls:
        lines = group.splitlines()
        call = lines[-1]
        if code.count(call) != 1:
            return f"found {call} {code.count(call)} times"
        after = code.index(call) + 1
        start = after - len(lines)
        if start < end or code[start:after] != lines:
            return f"out of order or missing a line: {group}"
        if not end and "pcPhotoPoint(" in call and any("(" in line for line in code[:start]):
            return f"another call before {call}"
        end = after
    return None


def engines(check: Checks) -> None:
    for rel, names, hooks in HOOKS:
        for engine, top in (("Original", ROOT / "src"), ("Enhanced", ROOT / "engine/src")):
            func = names if isinstance(names, str) else names[engine == "Enhanced"]
            if not func:
                continue
            code = body((top / rel).read_text(), func)
            calls = hooks(engine == "Enhanced")
            wrong = hooks_missing(code, calls)
            if not check(wrong is None, f"{engine} {func}: frame hooks in order", wrong or ""):
                continue
            for group in calls:
                lines = group.splitlines()
                after = code.index(lines[-1]) + 1
                for i in range(after - len(lines), after):
                    missing = hooks_missing(code[:i] + code[i + 1:], calls)
                    check(missing is not None, f"{engine} {func}: catches removal of line {i + 1} ({code[i]})")


if __name__ == "__main__":
    checks = Checks()
    engines(checks)
    raise SystemExit(bool(checks.failures))
