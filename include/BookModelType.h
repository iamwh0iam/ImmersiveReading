#pragma once

#include <cstddef>

namespace immersive_reading
{
    enum class ModelType
    {
        BookStandard = 0,
        BookTall = 1,
        Journal = 2,
        Note = 3
    };

    constexpr std::size_t kModelTypeCount = 4;

    constexpr std::size_t ToIndex(ModelType type)
    {
        switch (type) {
        case ModelType::BookStandard:
            return 0;
        case ModelType::BookTall:
            return 1;
        case ModelType::Journal:
            return 2;
        case ModelType::Note:
            return 3;
        default:
            return 0;
        }
    }

    constexpr const char* ModelTypeToString(ModelType type)
    {
        switch (type) {
        case ModelType::BookStandard:
            return "BookStandard";
        case ModelType::BookTall:
            return "BookTall";
        case ModelType::Journal:
            return "Journal";
        case ModelType::Note:
            return "Note";
        default:
            return "BookStandard";
        }
    }
}