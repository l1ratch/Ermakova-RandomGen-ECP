// gost_params.hpp - генерация параметров p, q, a по ГОСТ Р 34.10-94
// (Процедура A и генерация a). Энтропия - из ThermalTRNG, без time/random.
#pragma once

#include "bigint.hpp"

struct GostParameters {
    BigInt p;
    BigInt q;
    BigInt a;
};

// t0 - разрядность p (по умолчанию 512). Needs one ThermalTRNG sample.
GostParameters generate_gost_parameters(int t0 = 512);
