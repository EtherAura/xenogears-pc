# The shop inventory test already compiles the ordinary shop. Keep the Gear
# shop's copies of shared names and its own panel calls separate.
# test: plain
xg_gameplay_code(gameplay_shoppage_gear_code "${XG_GAME_ROOT}/src/menu_gear_shop/gs_801D1304.c")
foreach(helper completeShopSale findInventoryCount clearShopScreen setupShopTotalNumber
        setupShopSellTitle showShopPartyMembers updateMenuSelection2)
    target_compile_definitions(gameplay_shoppage_gear_code PRIVATE ${helper}=gear_${helper})
endforeach()
xg_gameplay_test(gameplay_shoppagetest SOURCES src/system/test/shoppagetest.c
    GAME gameplay_shopinventorycount_code gameplay_shoppage_gear_code)
