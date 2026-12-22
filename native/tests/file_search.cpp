#include "shell/file_search.h"

#include <gtest/gtest.h>

#include <vector>

using namespace atrium;

TEST(FileSearchTest, TheServicesAnswerIsRead)
{
    std::vector<FoundFile> found;
    EXPECT_TRUE(file_search_detail::ParseReply("DC:\\Music\nFC:\\Music\\\xC3\x9C"
                                               "bung.mp3\n# 2 900000 ready\n",
                                               found));
    ASSERT_EQ(found.size(), 2u);
    EXPECT_TRUE(found[0].folder);
    EXPECT_EQ(found[0].path, L"C:\\Music");
    EXPECT_FALSE(found[1].folder);
    EXPECT_EQ(found[1].path, L"C:\\Music\\\u00DC"
                             L"bung.mp3");
}

TEST(FileSearchTest, NothingFoundIsAnAnswerToo)
{
    std::vector<FoundFile> found;
    EXPECT_TRUE(file_search_detail::ParseReply("# 0 900000 building\n", found));
    EXPECT_TRUE(found.empty());
}

TEST(FileSearchTest, ACutOffAnswerIsNone)
{
    std::vector<FoundFile> found;
    EXPECT_FALSE(file_search_detail::ParseReply("", found));
    EXPECT_FALSE(file_search_detail::ParseReply("FC:\\a.txt\nFC:\\b.t", found));
}
