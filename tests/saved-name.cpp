// The names received files are saved under (gtk-ui/saved_name.hpp): whatever name the sender gave, the file goes
// into the folder it is saved to, as a plain visible name.
#include "saved_name.hpp"

#include <glib/gstdio.h>
#include <unistd.h>

#include <cassert>
#include <cstdio>
#include <string>
#include <string_view>

using namespace Contrail;

namespace {

[[nodiscard]] std::string DirectoryOf(const std::string &path) {
  auto *directory = g_path_get_dirname(path.c_str());
  auto result = std::string(directory);
  g_free(directory);
  return result;
}

void Touch(const std::string &path) {
  auto *file = g_fopen(path.c_str(), "w");
  assert(file);
  fclose(file);
}

}  // namespace

int main() {
  // Plain names stay as they are, Unicode included.
  assert(SavedFileName("report.pdf", "x") == "report.pdf");
  assert(SavedFileName("Отчёт 2026.pdf", "x") == "Отчёт 2026.pdf");
  assert(SavedFileName("archive.tar.gz", "x") == "archive.tar.gz");

  // Folders are dropped, "/" and "\" both.
  assert(SavedFileName("../x", "f") == "x");
  assert(SavedFileName("a/../../x", "f") == "x");
  assert(SavedFileName("/etc/x", "f") == "x");
  assert(SavedFileName("..\\..\\x.desktop", "f") == "x.desktop");
  assert(SavedFileName("dir/", "f") == "f");

  // Nothing of a name left: the fallback, and "file" when that is empty too.
  assert(SavedFileName("..", "fallback.bin") == "fallback.bin");
  assert(SavedFileName(".", "fallback.bin") == "fallback.bin");
  assert(SavedFileName("", "fallback.bin") == "fallback.bin");
  assert(SavedFileName("   ", "fallback.bin") == "fallback.bin");
  assert(SavedFileName("", "") == "file");
  assert(SavedFileName("/", "../") == "file");
  assert(SavedFileName("..", "..") == "file");

  // Not a hidden file, no dots or spaces at the ends.
  assert(SavedFileName(".bashrc", "f") == "bashrc");
  assert(SavedFileName("...profile", "f") == "profile");
  assert(SavedFileName(" name.txt. ", "f") == "name.txt");

  // A NUL ends the name; control characters go.
  assert(SavedFileName(std::string_view("x\0y", 3), "f") == "x");
  assert(SavedFileName("a\nb\tc\x7f.txt", "f") == "abc.txt");
  assert(SavedFileName("\x1b[31mred.txt", "f") == "[31mred.txt");

  // Characters that reorder the text: "evil<RLO>fdp.exe" would show as "evilexe.pdf".
  assert(SavedFileName("evil\xE2\x80\xAE" "fdp.exe", "f") == "evilfdp.exe");
  assert(SavedFileName("a\xE2\x80\x8B" "b\xE2\x81\xA6" "c\xE2\x81\xA9\xEF\xBB\xBF.txt", "f") == "abc.txt");

  // Letters that look blank, tags and variation selectors go; other spaces become plain ones.
  assert(SavedFileName("invoice.pdf\xE3\x85\xA4" ".exe", "f") == "invoice.pdf.exe");
  assert(SavedFileName("a\xE2\xA0\x80" "b\xF3\xA0\x80\x81" "c\xEF\xB8\x8F.txt", "f") == "abc.txt");
  assert(SavedFileName("a\xC2\xA0" "b\xE2\x80\x83" "c.txt", "f") == "a b c.txt");

  // Bytes that aren't UTF-8 are replaced, not passed on.
  {
    const auto name = SavedFileName("bad\xff\xfe.txt", "f");
    assert(g_utf8_validate(name.data(), gssize(name.size()), nullptr));
    assert(name.find('/') == std::string::npos);
  }

  // Long names fit the file system with room for " (n)", keeping a short extension and whole characters.
  {
    auto longName = std::string();
    for (auto i = 0; i < 150; ++i) longName += "я";
    const auto name = SavedFileName(longName + ".pdf", "f");
    assert(name.size() <= 200);
    assert(name.size() > 4 && name.substr(name.size() - 4) == ".pdf");
    assert(g_utf8_validate(name.data(), gssize(name.size()), nullptr));
  }
  // The cut falls inside a three-byte character, and on a space before it: neither is kept.
  {
    auto longName = std::string("a");
    for (auto i = 0; i < 100; ++i) longName += "\xE2\x82\xAC";  // €
    const auto name = SavedFileName(longName, "f");
    assert(name.size() <= 200 && name.size() == 1 + 66 * 3);
    assert(g_utf8_validate(name.data(), gssize(name.size()), nullptr));
    const auto spaced = SavedFileName(std::string(199, 'b') + " " + std::string(50, 'c'), "f");
    assert(spaced == std::string(199, 'b'));
  }

  // Saved into a folder: every name stays in it, even the one already taken, and nothing existing is replaced.
  {
    auto *root = g_dir_make_tmp("saved-name-XXXXXX", nullptr);
    assert(root);
    const auto home = std::string(root);
    g_free(root);
    const auto downloads = home + "/Downloads";
    assert(g_mkdir(downloads.c_str(), 0700) == 0);
    for (const auto *name : {"../x", "a/../../x", "/etc/x", "..", ".", "", ".bashrc",
                             "../../.config/autostart/a.desktop", "..\\x"}) {
      const auto path = UniqueSavePath(downloads, SavedFileName(name, "fallback"));
      assert(DirectoryOf(path) == downloads);
      assert(!g_file_test(path.c_str(), G_FILE_TEST_EXISTS));
      Touch(path);
    }
    // The taken "x" became "x (1)" and "x (2)", the taken "fallback" "fallback (1)".
    assert(g_file_test((downloads + "/x").c_str(), G_FILE_TEST_EXISTS));
    assert(g_file_test((downloads + "/x (1)").c_str(), G_FILE_TEST_EXISTS));
    assert(g_file_test((downloads + "/x (2)").c_str(), G_FILE_TEST_EXISTS));
    assert(g_file_test((downloads + "/fallback (1)").c_str(), G_FILE_TEST_EXISTS));
    assert(g_file_test((downloads + "/bashrc").c_str(), G_FILE_TEST_EXISTS));
    assert(g_file_test((downloads + "/a.desktop").c_str(), G_FILE_TEST_EXISTS));
    // A dangling link takes its name: the save goes beside it, not through it.
    assert(symlink((home + "/outside").c_str(), (downloads + "/link.txt").c_str()) == 0);
    assert(UniqueSavePath(downloads, "link.txt") == downloads + "/link (1).txt");
    // Nothing besides Downloads appeared next to it.
    auto *dir = g_dir_open(home.c_str(), 0, nullptr);
    auto entries = 0;
    while (g_dir_read_name(dir)) ++entries;
    g_dir_close(dir);
    assert(entries == 1);
    dir = g_dir_open(downloads.c_str(), 0, nullptr);
    while (const auto *entry = g_dir_read_name(dir)) g_remove((downloads + "/" + entry).c_str());
    g_dir_close(dir);
    g_rmdir(downloads.c_str());
    g_rmdir(home.c_str());
  }

  std::puts("saved-name: all passed");
  return 0;
}
