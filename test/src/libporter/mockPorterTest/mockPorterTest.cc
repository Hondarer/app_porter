#include <cplat/base/platform.h>
#if defined(PLATFORM_WINDOWS)
    #define _HAS_STD_BYTE 0
#endif
#include <testfw.h>
#include <mock_porter.h>

TEST(mockPorterTest, without_mock)
{
    // Arrange
    potr_type type = {}; // [状態] - 通信種別の出力先を用意する。

    // Pre-Assert

    // Act
    int rc = potr_service_get_type(nullptr, 17, &type); // [手順] - 設定パスに nullptr を渡す。

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, rc); // [確認_異常系] - 実関数が引数不正を返すこと。
}

TEST(mockPorterTest, with_default_action)
{
    // Arrange
    NiceMock<Mock_porter> mock; // [状態] - Mock_porter を登録する。
    potr_type type = {};        // [状態] - 通信種別の出力先を用意する。

    // Pre-Assert

    // Act
    int rc = potr_service_get_type(nullptr, 17, &type); // [手順] - 設定パスに nullptr を渡す。

    // Assert
    EXPECT_EQ(POTR_ERR_INVALID_ARGUMENT, rc); // [確認_異常系] - 実関数が引数不正を返すこと。
}

TEST(mockPorterTest, overrides_result)
{
    // Arrange
    NiceMock<Mock_porter> mock; // [状態] - Mock_porter を登録する。
    potr_type type = {};        // [状態] - 通信種別の出力先を用意する。

    // Pre-Assert
    // [Pre-Assert確認_正常系] - 設定パスに nullptr、サービス ID に 17、指定した出力先で 1 回呼ばれること。
    // [Pre-Assert手順] - 通信種別を TCP に設定し、POTR_OK を返す。
    EXPECT_CALL(mock, potr_service_get_type(nullptr, 17, &type))
        .WillOnce(DoAll(SetArgPointee<2>(POTR_TYPE_TCP), Return(POTR_OK)));

    // Act
    int rc = potr_service_get_type(nullptr, 17, &type); // [手順] - 設定パスに nullptr を渡す。

    // Assert
    EXPECT_EQ(POTR_OK, rc);         // [確認_正常系] - 戻り値が POTR_OK であること。
    EXPECT_EQ(POTR_TYPE_TCP, type); // [確認_正常系] - 指定した通信種別が設定されること。
}
