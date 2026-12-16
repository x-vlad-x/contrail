// Albums shown narrower than they were laid out (gtk-ui/album_layout.hpp): the cells keep touching
// where they touched, keep their gaps, and fill the album.
#include "album_layout.hpp"

#include <cassert>
#include <climits>
#include <cstdio>
#include <random>

using namespace Contrail;

namespace {

// Every cell has room, inside the album's width, without overlapping another one: four lines at most, none taller
// than 1.5 times the width, a single picture 20 times at most.
void CheckCells(const std::vector<Size> &sizes, int maxWidth) {
  const auto cells = LayoutAlbum(sizes, maxWidth, 100, 2);
  assert(cells.size() == sizes.size());
  const auto maxBottom = (sizes.size() == 1) ? maxWidth * 20 : 6 * maxWidth + 3 * 2;
  for (auto i = std::size_t(0); i != cells.size(); ++i) {
    const auto &a = cells[i];
    assert(a.x >= 0 && a.y >= 0 && a.width > 0 && a.height > 0);
    assert(a.right() <= maxWidth && a.bottom() <= maxBottom);
    for (auto j = i + 1; j != cells.size(); ++j) {
      const auto &b = cells[j];
      assert(a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y);
    }
  }
}

}  // namespace

int main() {
  // Telegram's layout of three photos at 280 px: one tall on the left, two on the right.
  const auto cells = std::vector<Rect>{{0, 0, 173, 280}, {175, 0, 105, 139}, {175, 141, 105, 139}};
  const auto size = AlbumSize(cells);
  assert((size == Size{280, 280}));
  assert(AlbumHeightForWidth(size, 280) == 280);
  assert(AlbumHeightForWidth(size, 600) == 280);  // Never larger than laid out.
  for (const auto width : {280, 279, 250, 201, 160, 133, 100}) {
    const auto height = AlbumHeightForWidth(size, width);
    const auto left = ScaleAlbumCell(cells[0], size, width, height);
    const auto top = ScaleAlbumCell(cells[1], size, width, height);
    const auto bottom = ScaleAlbumCell(cells[2], size, width, height);
    // The album's edges are the cells' edges.
    assert(left.x == 0 && left.y == 0 && left.height == height);
    assert(top.x + top.width == width && bottom.y + bottom.height == height);
    // No overlap, and the gaps are the same on both sides of the right column.
    assert(left.x + left.width <= top.x);
    assert(top.x == bottom.x && top.width == bottom.width);
    assert(top.y + top.height <= bottom.y);
    const auto gapX = top.x - (left.x + left.width);
    const auto gapY = bottom.y - (top.y + top.height);
    assert(gapX >= 0 && gapX <= 2 && gapY >= 0 && gapY <= 2);
  }
  // Ten cells in rows: every row spans the whole width, at any width.
  auto grid = std::vector<Rect>();
  for (auto row = 0; row != 3; ++row) {
    const auto count = (row == 1) ? 4 : 3;
    const auto cell = (280 - (count - 1) * 2) / count;
    for (auto i = 0; i != count; ++i) {
      const auto x = i * (cell + 2);
      grid.push_back(Rect{x, row * 92, (i + 1 == count) ? 280 - x : cell, 90});
    }
  }
  const auto gridSize = AlbumSize(grid);
  for (const auto width : {280, 237, 199}) {
    const auto height = AlbumHeightForWidth(gridSize, width);
    auto right = 0;
    for (const auto &cell : grid) {
      const auto scaled = ScaleAlbumCell(cell, gridSize, width, height);
      assert(scaled.width > 0 && scaled.height > 0);
      right = std::max(right, scaled.x + scaled.width);
    }
    assert(right == width);
  }
  assert(ScaleAlbumCell(Rect{0, 0, 10, 10}, Size(), 100, 100) == Rect());
  // The arithmetic of the official apps: an even pair, and three with a tall first one.
  assert((LayoutAlbum({{800, 800}, {800, 800}}, 280, 100, 2) == std::vector<Rect>{{0, 0, 139, 139}, {141, 0, 139, 139}}));
  const auto three = LayoutAlbum({{600, 1200}, {800, 800}, {800, 800}}, 280, 100, 2);
  assert(three.size() == 3 && three[0].x == 0 && three[0].height == 280 && three[1].x == three[2].x);
  assert(three[1].right() <= 280 && three[2].bottom() == 280);
  // Ten pictures fill every line, without overlapping.
  const auto many = LayoutAlbum(std::vector<Size>(10, Size{800, 600}), 280, 100, 2);
  assert(many.size() == 10);
  for (auto i = std::size_t(0); i != many.size(); ++i) {
    assert(many[i].width > 0 && many[i].height > 0 && many[i].right() <= 280);
    for (auto j = i + 1; j != many.size(); ++j) {
      const auto &a = many[i], &b = many[j];
      assert(a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y);
    }
  }
  assert(LayoutAlbum({}, 280, 100, 2).empty());
  // Ordinary albums as the official apps lay them out.
  assert((LayoutAlbum({{1920, 1080}, {1080, 1920}, {1080, 1080}, {1600, 1200}}, 280, 100, 2)
          == std::vector<Rect>{{0, 0, 280, 158}, {0, 160, 100, 95}, {102, 160, 49, 95}, {153, 160, 127, 95}}));
  assert((LayoutAlbum({{1080, 1920}, {1920, 1080}, {1080, 1080}, {1080, 1350}}, 280, 100, 2)
          == std::vector<Rect>{{0, 0, 158, 280}, {160, 0, 100, 55}, {160, 57, 100, 98}, {160, 157, 100, 123}}));
  assert((LayoutAlbum({{1280, 720}, {1280, 720}, {720, 1280}}, 280, 100, 2)
          == std::vector<Rect>{{0, 0, 280, 158}, {0, 160, 139, 78}, {141, 160, 139, 78}}));
  assert((LayoutAlbum({{1080, 2400}, {1280, 960}}, 280, 100, 2) == std::vector<Rect>{{0, 0, 150, 96}, {152, 0, 128, 96}}));
  assert((LayoutAlbum({{1600, 900}, {1600, 900}}, 280, 100, 2) == std::vector<Rect>{{0, 0, 280, 139}, {0, 141, 280, 139}}));
  assert((LayoutAlbum({{1080, 1920}}, 280, 100, 2) == std::vector<Rect>{{0, 0, 280, 497}}));
  // Two long screenshots between wide photos: the official arithmetic gives one of them a negative width (#43).
  CheckCells({{1920, 1080}, {1080, 6000}, {1080, 6000}, {1600, 1200}}, 280);
  CheckCells({{1920, 1080}, {1080, 4000}, {1080, 4000}, {1280, 720}}, 280);
  // Sizes no picture has: nothing overflows, every cell has room.
  const int extremes[] = {INT_MIN, -1, 0, 1, 2, 10, 1000, 100000, 1 << 20, INT_MAX / 2, INT_MAX - 1, INT_MAX};
  for (const auto width : extremes) {
    for (const auto height : extremes) {
      CheckCells({{width, height}}, 280);
      CheckCells({{width, height}, {height, width}}, 280);
      CheckCells({{width, height}, {1000, 1000}, {height, width}}, 280);
      CheckCells({{1, INT_MAX}, {width, height}, {INT_MAX, 1}, {width, height}}, 280);
      CheckCells(std::vector<Size>(10, Size{width, height}), 280);
    }
  }
  assert((LayoutAlbum({{1, INT_MAX}}, 280, 100, 2) == std::vector<Rect>{{0, 0, 280, 5600}}));
  assert((LayoutAlbum({{INT_MAX, 1}}, 280, 100, 2) == std::vector<Rect>{{0, 0, 280, 14}}));
  // Any number of any pictures in an album of either width.
  auto random = std::mt19937(43);
  const auto side = [&] {
    return (random() % 4) ? extremes[random() % std::size(extremes)] : int(random() % INT_MAX);
  };
  for (auto round = 0; round != 50'000; ++round) {
    auto sizes = std::vector<Size>(1 + random() % 10);
    for (auto &size : sizes) size = {side(), side()};
    CheckCells(sizes, (round % 2) ? 280 : 420);
  }
  std::puts("album layout: ok");
  return 0;
}
