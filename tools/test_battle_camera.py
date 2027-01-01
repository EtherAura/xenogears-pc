#!/usr/bin/env python3
"""Check where the two engines hand their drawing matrices to the player.

The controller and sprite tests run real C. These checks cover the order
between functions in the battle loop, in particular the first script pass
and the extra passes that can follow it on a slow frame.
"""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
CAMERA = "battle/b_800B7C28.c"
FRAME = "battle/b_800BD1FC.c"
MATRIX = "&battleCameraBlock.m20_renderingMatrix"
SET = f"setCurrentRenderingMatrix({MATRIX});"


def hooks(enhanced):
    yield CAMERA, "resetBattleCameraMode", ["pcBattleCameraReset();"]
    yield "battle/b_8009EBA8.c", "submitMechaForRendering_battle", [
        "MATRIX shadow = *sp20;", "CompMatrix(m1, sp20, sp20);",
        "addPrim(ot + z, &mecha->mB8_Polys[oddOrEven]);",
        "z = pcBattleCameraSoundDepth(", "mecha->m39_shadowShade = 0x6B - z / 8;",
    ]
    yield CAMERA, "renderBattleScene", [
        f"lookAtNoDivide({MATRIX}, &battleCameraEye, &battleCameraAt, &battleCameraUp);",
        "cam->m20_renderingMatrix.t[2] += battleSceneRenderingMatrixOffset.vz;",
        *(["if (!pcBattle60Defer)",
           "pcBattleDrawScene(battleCameraEye, battleCameraAt, pcBattle60EyeD, pcBattle60AtD);"]
          if enhanced else ["pcBattleDrawScene(battleCameraEye, battleCameraAt);"]),
    ]
    yield CAMERA, "pcBattleDrawScene", [
        "if (pcBattleCameraView(&eye, &at, &view, &target))", "pcBattleCameraKeep(m);",
        "hwClockHold(1);", "lookAtNoDivide(m, &view, &target, &battleCameraUp);", "hwClockHold(0);",
        *(f"m->t[{i}] += battleSceneRenderingMatrixOffset.v{axis};" for i, axis in enumerate("xyz")),
        "eye = view;", "at = target;",
        *(["currentRenderingMatrix = *m;", "pcBattleCameraViewPrecise(eyeD, atD, viewD, targetD);",
           "gtePrecisionViewOffset(viewOff);", "gtePrecisionViewOffset(NULL);",
           "pcBattle60DrawnEye = eye;", "pcBattle60DrawnAt = at;"]
          if enhanced else []),
        "battleDrawEnv(m, 0, 0, battleBssBlock.m8C54_currentOT, battleBssBlock.m8C84_oddOrEven, &eye, &at, 0x1000);",
    ]
    yield FRAME, "battleRender", [
        "updateBattleCamera();", "pcBattleCameraStep(battleCameraMode, currentBattleConfig.m2_arenaId);",
        *(["pcBattle60SceneBegin();"] if enhanced else []),
        "renderBattleScene();", SET, "renderMechasBattle(", "execSpritesCallbacksList1();",
        f"if (pcBattleCameraEnd({MATRIX}))", SET, "execSpritesCallbacksList2();",
        "updateBattleCamera();", "execSpritesCallbacksList2();",
        *(["pcBattleSceneSave();", "pcBattle60SceneEnd();"] if enhanced else []),
    ]
    yield "battle/b_80089B50.c", "battleHandleInput", [
        "newPadButtonForDialogs = battleIsPaused && !isControllerConnected(1) "
        "? newPadButtonForDialogs & 0x800 : newPadButtonForDialogs2;",
        "newPadButtonForDialogs = (newPadButtonForDialogs2 & ~0x800) | (newPadButtonForDialogs & 0x800);",
        "newPadButtonForDialogs &= 0x800;",
        "newPadButtonForDialogs = pcBattleCameraButtons(newPadButtonForDialogs);",
        "pad = newPadButtonForField;",
    ]
    flips = ["actor->mAC_x2_facing ^= 1;", "actor->m3C_x3_flipX ^= 1;"]
    yield "main/sprite.c", "renderSpriteActor", [
        "isBattleOverlayLoaded && pcBattleCameraMirrored();", "if (mirror)", *flips,
        "setupSpriteActorTransform(actor);", "submitSpriteActorToRendering(actor, ot);",
        "renderSpriteSquishedShadow(actor, ot);", "if (mirror)", *flips,
    ]
    if enhanced:
        yield "battle/b_800A8B0C.c", "renderMechasBattle", ["pcBattle60SceneAfterStep();"]
        yield CAMERA, "pcBattle60SceneAfterStep", [
            "if (!pcBattle60Defer) return;", "pcBattle60Defer = 0;",
            *(f"{vec}D[{i}] = pcBattle60MidD(pcBattle60{vec.title()}D[{i}], (double){vec}.v{axis});"
              for vec in ("eye", "at") for i, axis in enumerate("xyz")),
            "currentRenderingMatrix = battleCameraBlock.m20_renderingMatrix;",
            "eye = pcBattle60Eye;", "at = pcBattle60At;",
            "eyeD[k] = pcBattle60EyeD[k];", "atD[k] = pcBattle60AtD[k];",
            "pcBattleDrawScene(eye, at, eyeD, atD);",
        ]
        yield CAMERA, "pcBattle60SceneEnd", [
            "pcBattle60Defer = 0;", "gtePrecisionViewOffset(NULL);",
            "if (pcBattle60Restore)", f"{MATRIX[1:]} = pcBattle60Matrix;",
            "currentRenderingMatrix = pcBattle60Current;", "pcBattle60Restore = 0;",
        ]
        yield FRAME, "pcBattleSceneSave", [
            "const MATRIX* drawn = pcBattleCameraDrawn();",
            "pcBattleDrawnMatrix = drawn ? *drawn : battleCameraBlock.m20_renderingMatrix;",
        ]


def body(path, name):
    source = re.sub(r"/\*.*?\*/|//[^\n]*", "", path.read_text(), flags=re.S)
    # A definition starts at the left margin and ends at the next unindented brace.
    match = re.search(r"^(?:static )?void " + name + r"\([^;{}]*\)\s*\{(.*?)^\}", source, re.M | re.S)
    if not match:
        raise AssertionError(f"{path}: missing {name}")
    return " ".join(match[1].split())


def ordered(code, steps):
    # Match every occurrence, so an early script pass cannot hide behind a
    # second call in the catch-up loop, nor can the input be sampled twice.
    return [token for _, token in sorted((m.start(), s) for s in set(steps)
                                          for m in re.finditer(re.escape(s), code))]


class BattleCamera(unittest.TestCase):
    def test_hooks(self):
        for tree in ("src", "engine/src"):
            for path, name, steps in hooks(tree == "engine/src"):
                with self.subTest(tree=tree, function=name):
                    code = body(ROOT / tree / path, name)
                    self.assertEqual(ordered(code, steps), steps)
                    for step in set(steps):
                        for match in re.finditer(re.escape(step), code):
                            missing = code[:match.start()] + code[match.end():]
                            self.assertNotEqual(ordered(missing, steps), steps, step)


if __name__ == "__main__":
    unittest.main()
