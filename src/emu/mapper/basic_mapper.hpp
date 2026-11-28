#pragma once

#include <emu/common.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

class BasicMapper : public Mapper
{
public:
    void hard_reset() override;

protected:
    BasicMapper() = default;
};

} // namespace mite
