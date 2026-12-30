# test: plain
xg_gameplay_code(gameplay_pictureglyphs_battle_code "${XG_GAME_ROOT}/src/battle/b_8008B478.c")
xg_gameplay_code(gameplay_pictureglyphs_gear_code "${XG_GAME_ROOT}/src/menu_gear_shop/gs_801CDC68.c")
# Both shops define these functions in their own overlay.
foreach(helper setupShopSellTitle setupShopTotalNumber drawShopMenu showShopPartyMembers clearShopScreen setShopDigitsColor)
    target_compile_definitions(gameplay_pictureglyphs_gear_code PRIVATE ${helper}=gear_${helper})
endforeach()
xg_gameplay_test(gameplay_pictureglyphstest SOURCES src/system/test/pictureglyphstest.c
    GAME gameplay_shopinventorycount_code gameplay_pictureglyphs_gear_code gameplay_pictureglyphs_battle_code)
