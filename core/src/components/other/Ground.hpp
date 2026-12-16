#pragma once

#include <array>
#include "lasecsimul/IComponentModel.hpp"

namespace lasecsimul::components {

/**
 * Referência de 0V. O nó do terra é eliminado da matriz como no MNA "de livro" (isGroundReference):
 * as linhas/colunas dele somem do stamp de quem o toca, e circuitos ligados só pelo terra viram
 * grupos separados. Com LASECSIMUL_GROUND_REFERENCE=0 volta a convenção antiga (.spec/archive/
 * legacy-v2/lasecsimul.spec, seção 7.3): o nó fica na matriz, puxado pra 0V com 1e9 S.
 */
class Ground final : public IComponentModel {
public:
    static constexpr double kGroundConductance = 1e9; // siemens — grande o bastante pra "fixar" 0V

    explicit Ground(Pin pin) : m_pins{std::move(pin)} {}

    const char* typeId() const override { return "other.ground"; }
    std::span<Pin> pins() override { return m_pins; }

    void stamp(MnaMatrixView& matrix) override { matrix.addConductanceToGround(m_pins[0], kGroundConductance); }
    /** O nó do terra é a referência (IComponentModel::isGroundReference): fora da matriz, e este stamp só vale com
     * LASECSIMUL_GROUND_REFERENCE=0. */
    bool isGroundReference() const override { return true; }

    void postStep(uint64_t) override {} // puramente algébrico

    size_t getState(uint8_t*, size_t) const override { return 0; }
    void setState(const uint8_t*, size_t) override {}

private:
    std::array<Pin, 1> m_pins;
};

} // namespace lasecsimul::components
