#ifndef PORTER_CONFIG_TEST_HELPER_H
#define PORTER_CONFIG_TEST_HELPER_H

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

class ConfigLineStream
{
  public:
    ConfigLineStream(std::initializer_list<const char *> lines)
    {
        for (const char *line : lines)
        {
            if (line != nullptr)
            {
                data_.append(line);
            }
        }
    }

    explicit ConfigLineStream(const std::vector<std::string> &lines)
    {
        for (const std::string &line : lines)
        {
            data_.append(line);
        }
    }

    explicit ConfigLineStream(std::string raw_bytes) : data_(std::move(raw_bytes)) {}

    void setChunkLimit(size_t max_size)
    {
        chunk_limit_ = max_size;
    }

    /* 続きを最大 size バイト読む。setChunkLimit() で上限を設けた場合は、それより短く読む。終端では 0 を返す。 */
    size_t readBytes(void *buf, size_t size)
    {
        size_t length = data_.size() - offset_;

        if (length > size)
        {
            length = size;
        }

        if (chunk_limit_ > 0U && length > chunk_limit_)
        {
            length = chunk_limit_;
        }

        if (length > 0U)
        {
            memcpy(buf, data_.data() + offset_, length);
            offset_ += length;
        }

        return length;
    }

  private:
    std::string data_;
    size_t offset_ = 0U;
    size_t chunk_limit_ = 0U;
};

#endif /* PORTER_CONFIG_TEST_HELPER_H */
