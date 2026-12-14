// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QImage>

#include <cstdint>
#include <string>
#include <vector>

#include "bridge/background_controller.h"
#include "ui/bridge_fixture.h"

namespace nightcap::ui::testing {
namespace {

using test_support::WriteFile;

// A 2×2 GIF whose frames are solid red, then solid blue, each shown for `centiseconds`, looping forever. Qt reads
// GIFs but cannot write them.
std::string TwoFrameGif(int centiseconds) {
    std::string out = "GIF89a";
    const auto u16 = [&out](int value) {
        out.push_back(static_cast<char>(value & 0xFF));
        out.push_back(static_cast<char>(value >> 8));
    };
    u16(2);
    u16(2);
    out += std::string("\xF0\x00\x00", 3);                                  // two-colour global table
    out += std::string("\xFF\x00\x00\x00\x00\xFF", 6);                      // red, blue
    out += std::string("\x21\xFF\x0BNETSCAPE2.0\x03\x01\x00\x00\x00", 19);  // loop forever
    for (int index = 0; index < 2; ++index) {
        out += std::string("\x21\xF9\x04\x04", 4);
        u16(centiseconds);
        out += std::string("\x00\x00", 2);
        out += std::string("\x2C\x00\x00\x00\x00", 5);
        u16(2);
        u16(2);
        out.push_back('\0');
        // LZW, 2-bit colours, 3-bit codes: clear, c, c, clear, c, c, end. Clearing every two keeps the codes 3 bits.
        const std::vector<int> codes = {4, index, index, 4, index, index, 5};
        std::uint32_t bits = 0;
        int count = 0;
        std::string data;
        for (const int code : codes) {
            bits |= static_cast<std::uint32_t>(code) << count;
            count += 3;
            while (count >= 8) {
                data.push_back(static_cast<char>(bits & 0xFF));
                bits >>= 8;
                count -= 8;
            }
        }
        if (count > 0) data.push_back(static_cast<char>(bits & 0xFF));
        out.push_back('\x02');
        out.push_back(static_cast<char>(data.size()));
        out += data;
        out.push_back('\0');
    }
    out.push_back('\x3B');
    return out;
}

class BackgroundControllerTest : public BridgeTest {
protected:
    BackgroundController& Open(const std::string& file, int dim = 0) {
        WriteFile(config_file(), "version: 1\nlauncher:\n  background: picture\n  background_file: " + file +
                                     "\n  background_dim: " + std::to_string(dim) + "\n");
        Backend& backend = Start();
        EXPECT_TRUE(backend.config()->ready()) << backend.config()->problem().toStdString();
        BackgroundController& background = *backend.background();
        background.setSize(QSize(40, 20));
        return background;
    }

    std::string Path(const char* name) const { return (root() / name).string(); }
};

TEST_F(BackgroundControllerTest, NoBackgroundShowsNothing) {
    WriteFile(config_file(), "version: 1\n");
    BackgroundController& background = *Start().background();
    background.setSize(QSize(40, 20));
    QTest::qWait(50);
    EXPECT_FALSE(background.shown());
    EXPECT_TRUE(background.problem().isEmpty());
}

// Dim is the launcher's own background laid over the picture by the window, so the frame stays as the picture is.
TEST_F(BackgroundControllerTest, AStillPictureShowsAsItIsWhateverTheDim) {
    QImage red(80, 40, QImage::Format_RGB32);
    red.fill(Qt::red);
    ASSERT_TRUE(red.save(QString::fromStdString(Path("still.png"))));
    BackgroundController& background = Open(Path("still.png"), 70);
    ASSERT_TRUE(WaitFor([&] { return background.shown(); })) << background.problem().toStdString();
    EXPECT_FALSE(background.animated());
    const QImage frame = background.frame();
    EXPECT_LE(frame.width(), 40);
    const QColor middle = frame.pixelColor(frame.width() / 2, frame.height() / 2);
    EXPECT_EQ(middle.red(), 255);
    EXPECT_EQ(middle.green(), 0);
}

TEST_F(BackgroundControllerTest, AMissingPictureSaysWhyAndShowsNothing) {
    BackgroundController& background = Open(Path("gone.png"));
    ASSERT_TRUE(WaitFor([&] { return !background.problem().isEmpty(); }));
    EXPECT_FALSE(background.shown());
    EXPECT_TRUE(background.problem().contains(QStringLiteral("gone.png"))) << background.problem().toStdString();
}

TEST_F(BackgroundControllerTest, AFileThatIsNoPictureSaysWhy) {
    WriteFile(root() / "notes.png", "not a picture");
    BackgroundController& background = Open(Path("notes.png"));
    ASSERT_TRUE(WaitFor([&] { return !background.problem().isEmpty(); }));
    EXPECT_FALSE(background.shown());
}

TEST_F(BackgroundControllerTest, AnAnimationMovesOnlyWhilePlaying) {
    WriteFile(root() / "loop.gif", TwoFrameGif(5));
    BackgroundController& background = Open(Path("loop.gif"));
    ASSERT_TRUE(WaitFor([&] { return background.shown(); })) << background.problem().toStdString();
    EXPECT_TRUE(background.animated());
    // Not yet playing: the first frame stays.
    const int first = background.frames();
    QTest::qWait(200);
    EXPECT_EQ(background.frames(), first);
    background.setPlaying(true);
    ASSERT_TRUE(WaitFor([&] { return background.frames() >= first + 3; }, 2000));
    EXPECT_EQ(background.frame().pixelColor(0, 0).blue() > 0, (background.frames() - first) % 2 == 1);
    background.setPlaying(false);
    const int paused = background.frames();
    QTest::qWait(250);
    EXPECT_EQ(background.frames(), paused);
}

TEST_F(BackgroundControllerTest, AnAnimationDrawsAtMost30FramesASecond) {
    WriteFile(root() / "fast.gif", TwoFrameGif(2));
    BackgroundController& background = Open(Path("fast.gif"));
    ASSERT_TRUE(WaitFor([&] { return background.shown(); }));
    const int first = background.frames();
    background.setPlaying(true);
    QTest::qWait(500);
    background.setPlaying(false);
    // 20 ms frames would give 25; 33 ms gives at most 15, and the timer can be late but never early.
    EXPECT_LE(background.frames() - first, 16);
    EXPECT_GE(background.frames() - first, 5);
}

TEST(BackgroundPrepare, BlurKeepsAQuarterOfTheSizeForTheRendererToScaleUp) {
    QImage split(200, 100, QImage::Format_RGB32);
    split.fill(Qt::black);
    for (int y = 0; y < 100; ++y) {
        for (int x = 100; x < 200; ++x) split.setPixel(x, y, qRgb(255, 255, 255));
    }
    const QImage sharp = PrepareBackground(split, QSize(200, 100), config::BackgroundFit::kFill, 0);
    EXPECT_EQ(sharp.size(), QSize(200, 100));
    const QImage soft = PrepareBackground(split, QSize(200, 100), config::BackgroundFit::kFill, 20);
    EXPECT_EQ(soft.size(), QSize(50, 25));
    const int edge = qGray(soft.pixel(25, 12));
    EXPECT_GT(edge, 40);
    EXPECT_LT(edge, 215);
    EXPECT_LT(qGray(soft.pixel(2, 12)), 40);
}

// How wide a black-to-white edge spreads, in pixels of the area the picture is drawn into.
int EdgeSpread(const QImage& image, int target_width) {
    int soft = 0;
    for (int x = 0; x < image.width(); ++x) {
        const int gray = qGray(image.pixel(x, image.height() / 2));
        if (gray > 12 && gray < 243) ++soft;
    }
    return soft * target_width / image.width();
}

// Blur is about that many pixels of the drawn picture: a little stays a little.
TEST(BackgroundPrepare, ALowBlurOnlySoftensThePicture) {
    QImage split(200, 100, QImage::Format_RGB32);
    split.fill(Qt::black);
    for (int y = 0; y < 100; ++y) {
        for (int x = 100; x < 200; ++x) split.setPixel(x, y, qRgb(255, 255, 255));
    }
    const QImage one = PrepareBackground(split, QSize(200, 100), config::BackgroundFit::kFill, 1);
    EXPECT_EQ(one.size(), QSize(100, 50));
    EXPECT_LE(EdgeSpread(one, 200), 8);
    const QImage two = PrepareBackground(split, QSize(200, 100), config::BackgroundFit::kFill, 2);
    EXPECT_LE(EdgeSpread(two, 200), 16);
    // More blur never spreads less.
    int last = 0;
    for (int blur = 1; blur <= 40; ++blur) {
        const int spread =
            EdgeSpread(PrepareBackground(split, QSize(200, 100), config::BackgroundFit::kFill, blur), 200);
        EXPECT_GE(spread + 4, last) << blur;
        last = std::max(last, spread);
    }
}

// Every frame of an animation is prepared, so it keeps the quarter-size copy whatever the blur: no more work per
// frame than a strong blur. A still picture is prepared once and gets the finer half-size copy.
TEST(BackgroundPrepare, AnAnimationsFramesKeepTheQuarterSizeCopy) {
    QImage split(200, 100, QImage::Format_RGB32);
    split.fill(Qt::black);
    for (int y = 0; y < 100; ++y) {
        for (int x = 100; x < 200; ++x) split.setPixel(x, y, qRgb(255, 255, 255));
    }
    for (const int blur : {1, 4, 7}) {
        EXPECT_EQ(PrepareBackground(split, QSize(200, 100), config::BackgroundFit::kFill, blur, true).size(),
                  QSize(50, 25))
            << blur;
        EXPECT_EQ(PrepareBackground(split, QSize(200, 100), config::BackgroundFit::kFill, blur).size(), QSize(100, 50))
            << blur;
    }
    // Still softer at a low blur than a quarter copy blurred on top.
    EXPECT_LT(EdgeSpread(PrepareBackground(split, QSize(200, 100), config::BackgroundFit::kFill, 1, true), 200), 16);
}

TEST(BackgroundPrepare, FillCoversTheAreaAndFitCentresThePicturesShape) {
    EXPECT_EQ(DrawnArea(QSizeF(50, 25), QSizeF(200, 200), false), QRectF(0, 0, 200, 200));
    EXPECT_EQ(DrawnArea(QSizeF(50, 25), QSizeF(200, 200), true), QRectF(0, 50, 200, 100));
}

TEST(BackgroundPrepare, FillCropsToTheAreaAndFitKeepsTheWholePicture) {
    QImage wide(400, 100, QImage::Format_RGB32);
    wide.fill(Qt::green);
    const QImage filled = PrepareBackground(wide, QSize(100, 100), config::BackgroundFit::kFill, 0);
    EXPECT_EQ(filled.width(), filled.height());
    const QImage fitted = PrepareBackground(wide, QSize(100, 100), config::BackgroundFit::kFit, 0);
    EXPECT_EQ(fitted.width(), 4 * fitted.height());
    EXPECT_LE(fitted.width(), 100);
}

}
}
