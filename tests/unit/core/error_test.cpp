#include <danji/core/types.h>

#include <gtest/gtest.h>

#include <windows.h>

#include <dxgi.h>

namespace danji {
namespace {

TEST(Error, MakeErrorCarriesCodeMessageAndLocation) {
    const auto unexpected = makeError(ErrorCode::NotFound, "camera missing");
    const Error& error = unexpected.error();
    EXPECT_EQ(error.code, ErrorCode::NotFound);
    EXPECT_EQ(error.message, "camera missing");
    EXPECT_EQ(error.platformCode, 0);
    EXPECT_GT(error.where.line(), 0U);
}

TEST(Error, FromHResultIncludesContextSystemMessageAndCode) {
    const Error error = Error::fromHResult(E_ACCESSDENIED, "open camera");
    EXPECT_EQ(error.code, ErrorCode::Platform);
    EXPECT_EQ(error.platformCode, static_cast<std::int32_t>(E_ACCESSDENIED));
    EXPECT_TRUE(error.message.starts_with("open camera: ")) << error.message;
    EXPECT_NE(error.message.find("hr=0x80070005"), std::string::npos) << error.message;
    // The system text sits between the context and the code.
    EXPECT_GT(error.message.size(), std::string("open camera: x (hr=0x80070005)").size());
}

TEST(Error, FromHResultClassifiesKnownCodes) {
    EXPECT_EQ(Error::fromHResult(DXGI_ERROR_DEVICE_REMOVED, "x").code, ErrorCode::DeviceLost);
    EXPECT_EQ(Error::fromHResult(DXGI_ERROR_DEVICE_RESET, "x").code, ErrorCode::DeviceLost);
    EXPECT_EQ(Error::fromHResult(E_OUTOFMEMORY, "x").code, ErrorCode::ResourceExhausted);
    EXPECT_EQ(Error::fromHResult(E_INVALIDARG, "x").code, ErrorCode::InvalidArgument);
    EXPECT_EQ(Error::fromHResult(E_NOTIMPL, "x").code, ErrorCode::Unsupported);
}

TEST(Error, ResultPropagatesThroughExpected) {
    auto fails = []() -> Result<int> { return makeHResultError(E_FAIL, "step"); };
    const Result<int> result = fails();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().code, ErrorCode::Platform);
}

}  // namespace
}  // namespace danji
