#pragma once

#include <Eigen/Dense>
#include <Eigen/SparseLU>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace lasecsimul::simulation {

/**
 * Um sistema linear independente — um componente conectado do grafo de nós (DFS em Netlist).
 * Grupos nunca compartilham estado mutável entre si, por isso podem ser resolvidos em paralelo sem
 * sincronização (ver .spec/archive/legacy-v2/lasecsimul.spec, seção 7.1).
 *
 * Dimensão da matriz = nós do grupo + variáveis extras (correntes de ramo de fontes de tensão
 * ideais, ver seção 7.3) — alocadas uma vez no rebuild de topologia, nunca durante stamp(). As
 * linhas/colunas de variável extra vêm DEPOIS das de nó, na mesma matriz — MNA não distingue
 * incógnita de tensão de incógnita de corrente, é tudo resolvido junto pelo mesmo `Eigen::PartialPivLU`.
 *
 * LU densa com pivoteamento — substitui o método de Crout sem pivot do SimulIDE (risco de
 * imprecisão numérica em matrizes mal-condicionadas). Eigen::SparseLU é o caminho de upgrade
 * quando size() crescer além do que compensa matriz densa; não implementado preventivamente.
 */
class CircuitGroup {
public:
    struct MatrixStampEntry { uint32_t row; uint32_t column; double value; };
    struct RhsStampEntry { uint32_t row; double value; };
    struct StampContribution {
        std::vector<MatrixStampEntry> matrix;
        std::vector<RhsStampEntry> rhs;
        // Por linha local, onde estão a entrada da diagonal e a do lado direito desta contribuição (0 = ainda
        // não há; senão, posição + 1). Achado 2026-12-12: procurar a entrada do pino na lista custava o
        // quadrado do número de pinos, e o ESP32 tem 40 e é reestampado a cada mudança de saída.
        std::vector<uint32_t> diagonalAt, rhsAt;
    };

    /** A contribuição pendente devolvida segue válida até o commit: durante um stamp nenhum outro
     * dono entra em m_pendingStamps (ComponentMatrixView a guarda e evita um hash por entrada). */
    StampContribution& beginPendingStamp(uint32_t ownerId) {
        StampContribution& pending = m_pendingStamps[ownerId];
        for (const MatrixStampEntry& entry : pending.matrix) pending.diagonalAt[entry.row] = 0;
        for (const RhsStampEntry& entry : pending.rhs) pending.rhsAt[entry.row] = 0;
        pending.matrix.clear(); pending.rhs.clear();
        if (pending.diagonalAt.size() != totalSize()) {
            pending.diagonalAt.assign(totalSize(), 0);
            pending.rhsAt.assign(totalSize(), 0);
        }
        if (pending.matrix.capacity() < 16) pending.matrix.reserve(16);
        if (pending.rhs.capacity() < 8) pending.rhs.reserve(8);
        return pending;
    }
    void addPendingMatrix(uint32_t ownerId, uint32_t row, uint32_t column, double value) {
        addPendingMatrix(m_pendingStamps[ownerId], row, column, value);
    }
    void addPendingRhs(uint32_t ownerId, uint32_t row, double value, bool replace = false) {
        addPendingRhs(m_pendingStamps[ownerId], row, value, replace);
    }
    static void addPendingMatrix(StampContribution& pending, uint32_t row, uint32_t column, double value) {
        auto& entries = pending.matrix;
        if (row == column) {
            uint32_t& at = pending.diagonalAt[row];
            if (at != 0) { entries[at - 1].value += value; return; }
            entries.push_back({row, column, value});
            at = static_cast<uint32_t>(entries.size());
            return;
        }
        for (auto entry = entries.rbegin(); entry != entries.rend(); ++entry)
            if (entry->row == row && entry->column == column) { entry->value += value; return; }
        entries.push_back({row, column, value});
    }
    static void addPendingRhs(StampContribution& pending, uint32_t row, double value, bool replace = false) {
        auto& entries = pending.rhs;
        uint32_t& at = pending.rhsAt[row];
        if (at != 0) { entries[at - 1].value = replace ? value : entries[at - 1].value + value; return; }
        entries.push_back({row, value});
        at = static_cast<uint32_t>(entries.size());
    }
    void commitPendingStamp(uint32_t ownerId) {
        const StampContribution& pending = m_pendingStamps.at(ownerId);
        replaceStamp(ownerId, pending.matrix, pending.rhs);
    }
    CircuitGroup(std::vector<uint32_t> nodeIndices, uint32_t extraVariableCount = 0)
        : m_nodeIndices(std::move(nodeIndices)), m_extraVariableCount(extraVariableCount),
          m_admittance(Eigen::MatrixXd::Zero(totalSizeOf(m_nodeIndices, extraVariableCount),
                                              totalSizeOf(m_nodeIndices, extraVariableCount))),
          m_rhs(Eigen::VectorXd::Zero(totalSizeOf(m_nodeIndices, extraVariableCount))),
          m_lastSolution(Eigen::VectorXd::Zero(totalSizeOf(m_nodeIndices, extraVariableCount))),
          m_scaledAdmittance(Eigen::MatrixXd::Zero(totalSizeOf(m_nodeIndices, extraVariableCount),
                                                    totalSizeOf(m_nodeIndices, extraVariableCount))),
          m_scaledRhs(Eigen::VectorXd::Zero(totalSizeOf(m_nodeIndices, extraVariableCount))),
          m_scaledSolution(Eigen::VectorXd::Zero(totalSizeOf(m_nodeIndices, extraVariableCount))) {}

    size_t size() const { return m_nodeIndices.size(); } // só nós, sem variável extra
    size_t totalSize() const { return m_nodeIndices.size() + m_extraVariableCount; }
    const std::vector<uint32_t>& nodeIndices() const { return m_nodeIndices; }
    bool singular() const { return m_singular; }
    double lastReciprocalConditionEstimate() const { return m_lastRcond; }

    /** Acesso de escrita marca o grupo "admitância mudou" — próxima solve() vai refatorar. Como não
     * se sabe quais linhas mudaram, a próxima atualização de posto baixo varre a matriz inteira. */
    Eigen::MatrixXd& admittance() {
        m_admittanceChanged = true;
        m_untrackedAdmittanceWrite = true;
        return m_admittance;
    }

    /** Acesso de escrita marca só "corrente mudou" — próxima solve() reaproveita a fatoração. */
    Eigen::VectorXd& rhs() {
        m_currentChanged = true;
        return m_rhs;
    }

    void replaceStamp(uint32_t ownerId, const Eigen::MatrixXd& admittanceDelta, const Eigen::VectorXd& rhsDelta) {
        if (admittanceDelta.rows() != m_admittance.rows() || admittanceDelta.cols() != m_admittance.cols() ||
            rhsDelta.size() != m_rhs.size()) {
            throw std::invalid_argument("CircuitGroup::replaceStamp: stamp dimension mismatch");
        }

        std::vector<MatrixStampEntry> matrixEntries;
        std::vector<RhsStampEntry> rhsEntries;
        for (Eigen::Index row = 0; row < admittanceDelta.rows(); ++row)
            for (Eigen::Index column = 0; column < admittanceDelta.cols(); ++column)
                if (admittanceDelta(row, column) != 0.0)
                    matrixEntries.push_back({static_cast<uint32_t>(row), static_cast<uint32_t>(column), admittanceDelta(row, column)});
        for (Eigen::Index row = 0; row < rhsDelta.size(); ++row)
            if (rhsDelta(row) != 0.0) rhsEntries.push_back({static_cast<uint32_t>(row), rhsDelta(row)});
        replaceStamp(ownerId, matrixEntries, rhsEntries);
    }

    void replaceStamp(uint32_t ownerId, const std::vector<MatrixStampEntry>& matrixEntries,
                      const std::vector<RhsStampEntry>& rhsEntries) {
        StampContribution& previous = m_stamps[ownerId];
        bool matrixChanged = previous.matrix.size() != matrixEntries.size();
        if (!matrixChanged) for (size_t i = 0; i < matrixEntries.size(); ++i) {
            const auto& a = previous.matrix[i]; const auto& b = matrixEntries[i];
            if (a.row != b.row || a.column != b.column || a.value != b.value) { matrixChanged = true; break; }
        }
        bool rhsChanged = previous.rhs.size() != rhsEntries.size();
        if (!rhsChanged) for (size_t i = 0; i < rhsEntries.size(); ++i) {
            const auto& a = previous.rhs[i]; const auto& b = rhsEntries[i];
            if (a.row != b.row || a.value != b.value) { rhsChanged = true; break; }
        }
        if (matrixChanged) {
            // Linhas tocadas desde a última factor(): a atualização de posto baixo só confere estas (ver
            // tryLowRankUpdate), sem varrer a matriz inteira.
            if (m_rowTouchedSinceFactor.size() != static_cast<size_t>(m_admittance.rows())) {
                m_rowTouchedSinceFactor.assign(static_cast<size_t>(m_admittance.rows()), 0);
                m_untrackedAdmittanceWrite = true;
            }
            for (const auto& entry : previous.matrix) {
                m_admittance(entry.row, entry.column) -= entry.value;
                m_rowTouchedSinceFactor[entry.row] = 1;
            }
            for (const auto& entry : matrixEntries) {
                m_admittance(entry.row, entry.column) += entry.value;
                m_rowTouchedSinceFactor[entry.row] = 1;
            }
            previous.matrix = matrixEntries;
            m_admittanceChanged = true;
        }
        if (rhsChanged) {
            for (const auto& entry : previous.rhs) m_rhs(entry.row) -= entry.value;
            for (const auto& entry : rhsEntries) m_rhs(entry.row) += entry.value;
            previous.rhs = rhsEntries;
            m_currentChanged = true;
        }
    }

    void clearStamps() {
        m_stamps.clear();
        m_pendingStamps.clear();
        m_admittance.setZero();
        m_rhs.setZero();
        m_lastSolution.setZero();
        m_factorization.reset();
        m_sparseFactorization.reset();
        m_sparsePatternInitialized = false;
        m_useSparse = false;
        m_admittanceChanged = true;
        m_currentChanged = true;
        m_singular = false;
        m_direct = false;
        m_lastRcond = 0.0;
        m_baseValid = false;
        clearLowRankUpdate();
    }

    bool admittanceChanged() const { return m_admittanceChanged; }
    bool currentChanged() const { return m_currentChanged; }
    bool dirty() const { return m_admittanceChanged || m_currentChanged; }

    /** Fatoração em "ensemble" (ver `tryLowRankUpdate()`): de um passo para o outro quase sempre
     * mudam poucas linhas da matriz -- C/dt de capacitores com passo adaptativo, a região de um
     * amp-op, o modo de um pino de MCU. Em vez de refatorar tudo (LU densa O(n³) abaixo de
     * `kSparseThreshold`, esparsa acima), a mudança entra como correção de posto baixo sobre a
     * última fatoração completa (Woodbury). Refatora de verdade quando o padrão de não-zeros
     * muda, quando a correção fica grande ou mal condicionada, ou quando o resíduo não fecha. */
    void factor() {
        if (m_admittance.rows() == 0) {
            m_factorization.reset();
            m_singular = false;
            m_lastRcond = 0.0;
            m_admittanceChanged = false;
            m_baseValid = false;
            clearLowRankUpdate();
            return;
        }
        if (tryDirect()) {
            m_admittanceChanged = false;
            return;
        }
        if (tryLowRankUpdate()) {
            m_admittanceChanged = false;
            ++m_lowRankUpdates;
            return;
        }
        fullFactor();
        ++m_fullFactorizations;
    }

    /** Diagnóstico: fatorações completas e atualizações de posto baixo desde a criação. */
    uint64_t fullFactorizationCount() const { return m_fullFactorizations; }
    uint64_t lowRankUpdateCount() const { return m_lowRankUpdates; }

private:
    /** Um ou dois nós, sem corrente de ramo -- um pino ligado a outro, um RC --, com caminho claro para o terra: a
     * eliminação inteira cabe em solve(), sem fatoração guardada. É o grupo típico da rede de um pino de MCU, resolvido a
     * cada borda, e montar a LU (ou a atualização de posto baixo) de um 2 x 2 custava mais que todo o resto do passo.
     * Bloco flutuante, linha vazia ou sistema mal condicionado: o caminho geral, que sabe tratá-los. */
    bool tryDirect() {
        m_direct = false;
        const Eigen::Index n = m_admittance.rows();
        if (n > 2 || m_extraVariableCount != 0) return false;
        const double a = m_admittance(0, 0);
        if (!(a > 0.0) || !std::isfinite(a)) return false;
        if (n == 2) {
            const double b = m_admittance(0, 1), c = m_admittance(1, 0), d = m_admittance(1, 1);
            if (!(d > 0.0) || !std::isfinite(d) || !std::isfinite(b) || !std::isfinite(c)) return false;
            // Flutuante (applyFloatingGauge): cada linha soma zero. Aqui é preciso que falte muito para isso, e que o
            // determinante equilibrado esteja longe do zero: os dois pela mesma folga.
            if (b != 0.0 || c != 0.0) {
                if (std::abs(a + b) <= (a + std::abs(b)) * kNearlyFloatingTolerance &&
                    std::abs(c + d) <= (d + std::abs(c)) * kNearlyFloatingTolerance) return false;
                if (!(std::abs(1.0 - (b / a) * (c / d)) > kNearlyFloatingTolerance)) return false;
            }
        }
        clearLowRankUpdate();
        m_baseValid = false;
        m_factorization.reset();
        m_useSparse = false;
        m_singular = false;
        m_lastRcond = 1.0;
        m_direct = true;
        return true;
    }

    void solveDirect() {
        if (m_admittance.rows() == 1) {
            m_lastSolution(0) = m_rhs(0) / m_admittance(0, 0);
            return;
        }
        // Pivô parcial no sistema equilibrado: com as duas diagonais em 1 a linha do pivô é sempre a primeira.
        const double a = m_admittance(0, 0), b = m_admittance(0, 1), c = m_admittance(1, 0), d = m_admittance(1, 1);
        const double factor = c / a;
        m_lastSolution(1) = (m_rhs(1) - factor * m_rhs(0)) / (d - factor * b);
        m_lastSolution(0) = (m_rhs(0) - b * m_lastSolution(1)) / a;
    }

    void fullFactor() {
        m_direct = false;
        clearLowRankUpdate();
        m_baseValid = false;
        m_baseInverse.resize(0, 0);

        // Equilibração diagonal simétrica (Jacobi) antes de checar posto/condicionamento: sem isso,
        // um grupo que mistura condutância Norton-pra-terra "ideal" (Ground/FixedVolt/Clock/
        // VoltSource/WaveGen, todos ~1e9) com um componente de muitos pinos flutuantes (ex:
        // McuComponent, ~1e-6 -- ajustado pra ficar seguro SOZINHO, ver doc lá) faz
        // FullPivLU::rank() ficar bem abaixo de cols() mesmo sem nenhuma linha literalmente zerada,
        // porque o threshold do Eigen escala com o maior pivô (`maxPivot * size * epsilon`) -- 15
        // ordens de grandeza de spread sepultam as linhas fracas. Escalar cada linha/coluna i por
        // `1/sqrt(|A_ii|)` deixa a diagonal em ~1 e o spread relativo correto reaparece (resolve a
        // causa raiz pra qualquer combinação futura de magnitudes, não só este caso -- ver
        // .spec/archive/legacy-v2/lasecsimul-native-devices.spec seção 8.1). Variáveis extras (corrente
        // de ramo) têm escala própria de linha e de coluna -- ver computeEquilibration().
        const Eigen::Index n = m_admittance.rows();
        computeEquilibration();
        // A circuit whose only tie to ground is a 1 GOhm instrument input (oscilloscope G, probe,
        // frequency meter, logic analyzer) next to a 1e6 S ammeter has a ~1e15 condition number:
        // strictly it is grounded, numerically it is singular and the whole group used to read 0 V.
        // Only then retry treating such a nearly floating block as floating: its differences and
        // currents are unchanged and the absolute level of a 1 GOhm-grounded loop is arbitrary.
        // Circuits that factor today never take the retry.
        int strictReferences = -1;
        for (const double floatingTolerance : {1e-12, kNearlyFloatingTolerance}) {
            // Reutiliza o buffer e escala in-place. A expressão Dr*A*Dc criava duas matrizes diagonais
            // temporárias e um resultado novo em toda refatoração.
            m_scaledAdmittance = m_admittance;
            for (Eigen::Index column = 0; column < n; ++column) {
                const double columnScale = m_columnScale(column);
                for (Eigen::Index row = 0; row < n; ++row)
                    m_scaledAdmittance(row, column) *= m_rowScale(row) * columnScale;
            }

            const int references = applyFloatingGauge(m_admittance, m_rhs, static_cast<Eigen::Index>(m_nodeIndices.size()),
                                                      m_scaledAdmittance, m_gaugeWorkspace, floatingTolerance);
            if (strictReferences >= 0 && references <= strictReferences) break; // relaxing found nothing new
            strictReferences = references;

            if (static_cast<size_t>(n) >= kSparseThreshold) {
                Eigen::SparseMatrix<double> sparse = m_scaledAdmittance.sparseView(0.0, 1e-15);
                sparse.makeCompressed();
                size_t patternHash = static_cast<size_t>(sparse.nonZeros());
                for (int outer = 0; outer < sparse.outerSize(); ++outer)
                    for (Eigen::SparseMatrix<double>::InnerIterator it(sparse, outer); it; ++it)
                        patternHash ^= (static_cast<size_t>(it.row()) * 1315423911u + static_cast<size_t>(it.col()))
                                       + 0x9e3779b9u + (patternHash << 6) + (patternHash >> 2);
                if (!m_sparseFactorization) m_sparseFactorization = std::make_unique<SparseSolver>();
                if (!m_sparsePatternInitialized || patternHash != m_sparsePatternHash) {
                    m_sparseFactorization->analyzePattern(sparse);
                    m_sparsePatternHash = patternHash;
                    m_sparsePatternInitialized = true;
                }
                m_sparseFactorization->factorize(sparse);
                m_singular = m_sparseFactorization->info() != Eigen::Success;
                m_useSparse = !m_singular;
                m_factorization.reset();
                m_lastRcond = m_singular ? 0.0 : 1.0;
                m_admittanceChanged = false;
                if (m_singular) continue;
                storeBase();
                return;
            }
            m_useSparse = false;

            // PartialPivLU já calcula a fatoração usada pelo solve e fornece rcond(). O código
            // anterior fazia antes uma FullPivLU O(n³) completa apenas para descartar seu resultado,
            // duplicando quase todo o custo dos grupos densos.
            m_factorization.emplace(m_scaledAdmittance);
            m_lastRcond = m_factorization->rcond();
            if (!std::isfinite(m_lastRcond) || m_lastRcond <= 1e-14) {
                m_factorization.reset();
                m_lastSolution.setZero();
                m_singular = true;
                m_admittanceChanged = false;
                continue;
            }

            m_singular = false;
            m_admittanceChanged = false;
            storeBase();
            return;
        }
    }

    /** Fatores de equilibração do sistema resolvido: B = Dr·A·Dc, b' = Dr·b, x = Dc·y.
     *
     * Nós: Dr = Dc = 1/sqrt(|A_ii|), a equilibração simétrica de sempre (diagonal ~1).
     *
     * Variáveis extras (corrente de ramo): a diagonal da linha NÃO mede o tamanho da linha. Numa
     * fonte controlada (amp-op) ela é a impedância série (-1e-7 Ω), e 1/sqrt(1e-7) ≈ 3162
     * multiplicado pelo ganho (1e4) e pela escala do nó de entrada dava entradas ~3e9 na matriz
     * equilibrada. Bastava um bloco legítimo mas fracamente aterrado no mesmo grupo (LED apagado
     * atrás de um pino de MCU em alta impedância) para o rcond estimado cair abaixo de 1e-14 e o
     * grupo inteiro -- amp-ops, geradores, MCU -- ser declarado singular e zerado em toda solução,
     * apesar de a solução ser exata (resíduo ~1e-16). Por isso a coluna de cada variável extra é
     * normalizada pela maior entrada nas linhas de nó já escaladas, e a linha pela maior entrada
     * já escalada: as duas ficam com máximo 1 (um passo de Ruiz restrito às variáveis extras --
     * no caso medido, cond 5e14 -> 4e5, igual a um Ruiz completo). Circuitos sem variável extra
     * continuam com exatamente a mesma escala de antes. */
    void computeEquilibration() {
        const Eigen::Index n = m_admittance.rows();
        const Eigen::Index nodeCount = static_cast<Eigen::Index>(m_nodeIndices.size());
        m_rowScale = Eigen::VectorXd::Ones(n);
        for (Eigen::Index i = 0; i < nodeCount; ++i) {
            const double diag = std::abs(m_admittance(i, i));
            if (diag > 0.0) m_rowScale(i) = 1.0 / std::sqrt(diag);
        }
        m_columnScale = m_rowScale;
        for (Eigen::Index k = nodeCount; k < n; ++k) {
            double columnMax = 0.0;
            for (Eigen::Index row = 0; row < nodeCount; ++row)
                columnMax = std::max(columnMax, std::abs(m_admittance(row, k)) * m_rowScale(row));
            if (columnMax > 0.0 && std::isfinite(columnMax)) m_columnScale(k) = 1.0 / columnMax;
        }
        for (Eigen::Index k = nodeCount; k < n; ++k) {
            double rowMax = 0.0;
            for (Eigen::Index column = 0; column < n; ++column)
                rowMax = std::max(rowMax, std::abs(m_admittance(k, column)) * m_columnScale(column));
            if (rowMax > 0.0 && std::isfinite(rowMax)) m_rowScale(k) = 1.0 / rowMax;
        }
    }

    // A fatoração recém-feita vira a base das próximas atualizações de posto baixo. Na base densa
    // guarda também B_base⁻¹ (uma vez por base, ~o custo de mais uma LU): Z = B_base⁻¹·U vira cópia
    // de k colunas e a solução base vira um produto matriz-vetor, sem substituição triangular.
    void storeBase() {
        m_baseAdmittance = m_admittance;
        m_baseValid = true;
        m_updatesSinceBase = 0;
        m_staleStreak = 0;
        m_untrackedAdmittanceWrite = false;
        m_rowTouchedSinceFactor.assign(static_cast<size_t>(m_admittance.rows()), 0);
        m_rowChanged.assign(static_cast<size_t>(m_admittance.rows()), 0); // A = A_base
        m_baseColumnSlot.assign(static_cast<size_t>(m_admittance.rows()), -1);
        m_baseColumnCount = 0;
        if (!m_useSparse && m_factorization) m_baseInverse = m_factorization->inverse();
        else m_baseInverse.resize(0, 0);
    }

    // B_base⁻¹·e_row na base esparsa: uma substituição por linha e por base, guardada. Uma linha que fica na
    // correção (um pino que mudou de modo) custava uma substituição a cada atualização.
    Eigen::Ref<const Eigen::VectorXd> sparseBaseColumn(Eigen::Index row) {
        const Eigen::Index n = m_admittance.rows();
        int32_t& slot = m_baseColumnSlot[static_cast<size_t>(row)];
        if (slot < 0) {
            if (m_baseColumnCount == kBaseColumnCap) { // cheio: recomeça (quem esta' na correção volta em seguida)
                std::fill(m_baseColumnSlot.begin(), m_baseColumnSlot.end(), -1);
                m_baseColumnCount = 0;
            }
            if (m_baseColumns.rows() != n || m_baseColumns.cols() <= m_baseColumnCount)
                m_baseColumns.conservativeResize(n, std::min<Eigen::Index>(std::max<Eigen::Index>(2 * m_baseColumns.cols(), 8), kBaseColumnCap));
            slot = static_cast<int32_t>(m_baseColumnCount++);
            m_baseColumnUnit.setZero(n);
            m_baseColumnUnit(row) = 1.0;
            m_baseColumns.col(slot) = m_sparseFactorization->solve(m_baseColumnUnit);
        }
        return m_baseColumns.col(slot);
    }

    void clearLowRankUpdate() {
        m_updateRows.clear();
        m_updateCapacitance.reset();
        m_updateNeedsCheck = false;
    }

    // B_base⁻¹·rhs: produto pela inversa guardada (base densa) ou substituição esparsa.
    void baseSolveInto(const Eigen::VectorXd& rhs, Eigen::VectorXd& out) const {
        if (m_baseInverse.rows() == rhs.size()) out.noalias() = m_baseInverse * rhs;
        else if (m_useSparse) out = m_sparseFactorization->solve(rhs);
        else out = m_factorization->solve(rhs);
    }

    /** A = A_base + Δ, com Δ não nulo só nas linhas R (k = |R|). No sistema equilibrado com a
     * escala da base, B = B_base + U·V, U = I[:,R] e V = (Dr·Δ·Dc)[R,:]; Woodbury:
     *   B⁻¹b = B_base⁻¹b - Z·(I + V·Z)⁻¹·V·B_base⁻¹b,  Z = B_base⁻¹·U  (k soluções com a base).
     * Só vale com o MESMO padrão de não-zeros da base: é ele que decide quais blocos são
     * flutuantes e quais nós vazios recebem referência (`applyFloatingGauge`), e esses ajustes
     * de diagonal ficam embutidos em B_base. Mudou o padrão, refatora. */
    bool tryLowRankUpdate() {
        clearLowRankUpdate();
        const Eigen::Index n = m_admittance.rows();
        if (!m_baseValid || m_singular || m_baseAdmittance.rows() != n) return false;
        if (m_useSparse ? !m_sparseFactorization : !m_factorization) return false;

        // Linhas tocadas desde a última factor() valem só para esta chamada.
        struct ClearRecent {
            std::vector<uint8_t>& rows;
            ~ClearRecent() { std::fill(rows.begin(), rows.end(), uint8_t{0}); }
        } clearRecent{m_rowTouchedSinceFactor};

        // Quais linhas diferem da base (m_rowChanged) vale de uma chamada para a outra: só uma linha escrita
        // desde a última factor() pode ter mudado, e só ela é comparada. Depois de uma escrita sem rastreio
        // (admittance()), todas. Comparar as linhas já tocadas desde a base, a cada passo, era o maior custo do
        // Core num circuito com ESP32 (n = 98: ~80 linhas x 98 colunas por atualização).
        const size_t rows = static_cast<size_t>(n);
        const bool tracked = !m_untrackedAdmittanceWrite && m_rowTouchedSinceFactor.size() == rows && m_rowChanged.size() == rows;
        if (!tracked) m_rowChanged.assign(rows, 0);
        for (Eigen::Index row = 0; row < n; ++row) {
            if (tracked && !m_rowTouchedSinceFactor[static_cast<size_t>(row)]) continue;
            uint8_t changed = 0;
            for (Eigen::Index column = 0; column < n; ++column) {
                const double now = m_admittance(row, column), base = m_baseAdmittance(row, column);
                if (now == base) continue;
                if ((now == 0.0) != (base == 0.0)) return false; // padrão mudou
                changed = 1;
            }
            m_rowChanged[static_cast<size_t>(row)] = changed;
        }
        if (!tracked) { // m_rowChanged ficou exato: dali em diante, de novo só as linhas escritas
            m_untrackedAdmittanceWrite = false;
            if (m_rowTouchedSinceFactor.size() != rows) m_rowTouchedSinceFactor.assign(rows, 0);
        }
        Eigen::Index k = 0;
        Eigen::Index stale = 0; // linhas da correção que não mudam mais (só diferem da base antiga)
        for (size_t row = 0; row < rows; ++row) {
            if (!m_rowChanged[row]) continue;
            ++k;
            if (tracked && !m_rowTouchedSinceFactor[row]) ++stale;
        }
        if (k == 0) return true; // voltou exatamente à base: a fatoração base serve como está
        // Correção de posto k custa ~k soluções com a base; acima de n/4 refatorar compensa.
        if (k > std::max<Eigen::Index>(4, n / 4)) return false;
        // Linhas paradas que só diferem da base (o modo de um pino de MCU que mudou uma vez) pesam em toda
        // atualização, e ficavam: com menos de 3 delas a base nunca se renovava, e qual pino tinha ficado de
        // fora da base (sorte do instante da última fatoração) mudava o tempo da simulação inteira. Somadas,
        // quando já custaram o que custa uma fatoração, uma base nova as absorve: refatora uma vez.
        if (stale == 0) m_staleStreak = 0;
        else if ((m_staleStreak += static_cast<uint64_t>(stale)) >= kStaleRowBudget) return false;

        for (Eigen::Index row = 0; row < n; ++row)
            if (m_rowChanged[static_cast<size_t>(row)]) m_updateRows.push_back(row);
        m_updateV.resize(k, n);
        for (Eigen::Index j = 0; j < k; ++j) {
            const Eigen::Index row = m_updateRows[static_cast<size_t>(j)];
            for (Eigen::Index column = 0; column < n; ++column)
                m_updateV(j, column) = m_rowScale(row) * (m_admittance(row, column) - m_baseAdmittance(row, column)) * m_columnScale(column);
        }
        m_updateZ.resize(n, k);
        if (m_baseInverse.rows() == n) {
            for (Eigen::Index j = 0; j < k; ++j) m_updateZ.col(j) = m_baseInverse.col(m_updateRows[static_cast<size_t>(j)]);
        } else {
            for (Eigen::Index j = 0; j < k; ++j) m_updateZ.col(j) = sparseBaseColumn(m_updateRows[static_cast<size_t>(j)]);
        }
        if (!m_updateZ.allFinite()) { clearLowRankUpdate(); return false; }
        m_updateCapacitance.emplace(Eigen::MatrixXd::Identity(k, k) + m_updateV * m_updateZ);
        const double rcond = m_updateCapacitance->rcond();
        if (!std::isfinite(rcond) || rcond < 1e-10) { clearLowRankUpdate(); return false; }
        // Resíduo conferido contra a matriz real nas primeiras atualizações de cada base e depois
        // por amostragem (custa ~3 soluções); sempre que o sistema pequeno estiver menos folgado.
        ++m_updatesSinceBase;
        m_updateNeedsCheck = m_updatesSinceBase <= 4 || (m_updatesSinceBase % 64) == 0 || rcond < 1e-6;
        return true;
    }

public:
    /** Reusable buffers of applyFloatingGauge() (no allocation per factor()). */
    struct GaugeWorkspace {
        std::vector<Eigen::Index> parent, size, nodes;
        std::vector<double> rowNodeSum, rowNodeMagnitude, rowMagnitude;
        std::vector<uint8_t> floating;
    };

    /** Reference choices for the scaled matrix `scaled` of `admittance` (nodes are the first
     * `nodeCount` rows/columns, extra MNA variables follow):
     * - a closed, floating circuit has one free common-mode voltage; its differences and branch
     *   currents are still defined. Its lowest node gets an internal 0 V reference when shifting
     *   every node by the same amount leaves every equation of the circuit unchanged (every row's
     *   node coefficients sum to zero). Grounded circuits keep their authored reference and
     *   unrelated singular matrices still fail normally;
     * - a declared but unconnected node (all-zero row and column, no injected current) is pinned
     *   to 0 V so it cannot poison a valid group.
     * One column-major pass (contiguous in Eigen's storage) plus union-find over the nonzero
     * couplings: the former breadth-first search read the matrix row-wise and allocated two
     * vectors per connected block on every factor(), i.e. on every admittance change. */
    static int applyFloatingGauge(const Eigen::MatrixXd& admittance, const Eigen::VectorXd& rhs, Eigen::Index nodeCount,
                                  Eigen::MatrixXd& scaled, GaugeWorkspace& w, double floatingTolerance = 1e-12) {
        const Eigen::Index n = admittance.rows();
        const size_t count = static_cast<size_t>(n);
        w.parent.resize(count);
        for (size_t i = 0; i < count; ++i) w.parent[i] = static_cast<Eigen::Index>(i);
        w.rowNodeSum.assign(count, 0.0);
        w.rowNodeMagnitude.assign(count, 0.0);
        w.rowMagnitude.assign(count, 0.0);
        const auto find = [&w](Eigen::Index i) {
            while (w.parent[static_cast<size_t>(i)] != i) {
                w.parent[static_cast<size_t>(i)] = w.parent[static_cast<size_t>(w.parent[static_cast<size_t>(i)])];
                i = w.parent[static_cast<size_t>(i)];
            }
            return i;
        };
        for (Eigen::Index column = 0; column < n; ++column) {
            const double* values = admittance.data() + column * n;
            for (Eigen::Index row = 0; row < n; ++row) {
                const double value = values[row];
                if (value == 0.0) continue;
                const double magnitude = std::abs(value);
                w.rowMagnitude[static_cast<size_t>(row)] += magnitude;
                if (column < nodeCount) {
                    w.rowNodeSum[static_cast<size_t>(row)] += value;
                    w.rowNodeMagnitude[static_cast<size_t>(row)] += magnitude;
                }
                if (row != column) {
                    const Eigen::Index a = find(row), b = find(column);
                    // The smaller index becomes the root: every root is its block's lowest index.
                    if (a != b) w.parent[static_cast<size_t>(std::max(a, b))] = std::min(a, b);
                }
            }
        }
        w.size.assign(count, 0);
        w.nodes.assign(count, 0);
        w.floating.assign(count, 1);
        for (Eigen::Index i = 0; i < n; ++i) {
            const size_t root = static_cast<size_t>(find(i));
            ++w.size[root];
            if (i < nodeCount) ++w.nodes[root];
            const double magnitude = w.rowNodeMagnitude[static_cast<size_t>(i)];
            if (magnitude == 0.0 || std::abs(w.rowNodeSum[static_cast<size_t>(i)]) > magnitude * floatingTolerance)
                w.floating[root] = 0;
        }
        int floatingReferences = 0;
        for (Eigen::Index root = 0; root < n; ++root) {
            const size_t r = static_cast<size_t>(root);
            if (w.parent[r] != root) continue;
            if (w.size[r] == 1 && w.nodes[r] == 1 && w.rowMagnitude[r] == 0.0 && rhs(root) == 0.0) {
                scaled(root, root) = 1.0;
                continue;
            }
            // root is the block's lowest index, hence its first node whenever it has nodes.
            if (w.nodes[r] >= 2 && w.floating[r]) {
                scaled(root, root) += 1.0;
                ++floatingReferences;
            }
        }
        return floatingReferences;
    }

    const Eigen::VectorXd& solve() {
        m_currentChanged = false;
        if (m_direct) {
            solveDirect();
            if (!m_lastSolution.allFinite()) {
                m_lastSolution.setZero();
                m_singular = true;
                m_direct = false;
            }
            return m_lastSolution;
        }
        if (m_singular || (!m_useSparse && !m_factorization) || (m_useSparse && !m_sparseFactorization)) {
            m_lastSolution.setZero();
            return m_lastSolution;
        }
        // Sistema equilibrado: A'=Dr*A*Dc, b'=Dr*b, resolvido pra y; x verdadeiro = Dc*y (ver computeEquilibration()).
        m_scaledRhs = m_rowScale.cwiseProduct(m_rhs);
        baseSolveInto(m_scaledRhs, m_scaledSolution);
        if (m_updateCapacitance) { // correção de posto baixo (ver tryLowRankUpdate)
            m_updateProjected.noalias() = m_updateV * m_scaledSolution;
            m_updateCorrection = m_updateCapacitance->solve(m_updateProjected);
            m_scaledSolution.noalias() -= m_updateZ * m_updateCorrection;
        }
        m_lastSolution = m_columnScale.cwiseProduct(m_scaledSolution);
        if (m_updateNeedsCheck) {
            // Primeira solução depois de montar a correção: confere A·x = b na matriz real. Erro
            // numérico de Woodbury aparece grosseiro, não sutil; se aparecer, refatora e resolve.
            m_updateNeedsCheck = false;
            const double residual = (m_admittance * m_lastSolution - m_rhs).lpNorm<Eigen::Infinity>();
            const double reference = m_admittance.cwiseAbs().rowwise().sum().maxCoeff() * m_lastSolution.lpNorm<Eigen::Infinity>() +
                                     m_rhs.lpNorm<Eigen::Infinity>();
            if (!m_lastSolution.allFinite() || !(residual <= 1e-7 * reference)) {
                fullFactor();
                ++m_fullFactorizations;
                return solve();
            }
        }
        if (!m_lastSolution.allFinite()) {
            m_lastSolution.setZero();
            m_singular = true;
        }
        return m_lastSolution;
    }

    /** Valor da linha local `index` conforme a última solve() — tensão se `index < size()`,
     * corrente de ramo se `index >= size()`. Usado por ComponentMatrixView durante o stamp() do
     * próximo passo (lê o que o solver já sabe, nunca dispara um solve novo). */
    double valueOf(uint32_t localIndex) const { return m_lastSolution[static_cast<Eigen::Index>(localIndex)]; }

private:
    static Eigen::Index totalSizeOf(const std::vector<uint32_t>& nodeIndices, uint32_t extraVariableCount) {
        return static_cast<Eigen::Index>(nodeIndices.size() + extraVariableCount);
    }

    std::vector<uint32_t> m_nodeIndices; // índice global de nó, na ordem das linhas/colunas locais
    uint32_t m_extraVariableCount;
    Eigen::MatrixXd m_admittance;
    Eigen::VectorXd m_rhs;
    Eigen::VectorXd m_lastSolution;
    // Fatores de equilibração da última fullFactor() (B = Dr·A·Dc) -- ver computeEquilibration().
    Eigen::VectorXd m_rowScale;
    Eigen::VectorXd m_columnScale;
    Eigen::MatrixXd m_scaledAdmittance;
    GaugeWorkspace m_gaugeWorkspace;
    static constexpr double kNearlyFloatingTolerance = 1e-6;
    Eigen::VectorXd m_scaledRhs;
    Eigen::VectorXd m_scaledSolution;
    std::optional<Eigen::PartialPivLU<Eigen::MatrixXd>> m_factorization;
    using SparseSolver = Eigen::SparseLU<Eigen::SparseMatrix<double>, Eigen::COLAMDOrdering<int>>;
    std::unique_ptr<SparseSolver> m_sparseFactorization;
    size_t m_sparsePatternHash = 0;
    bool m_sparsePatternInitialized = false;
    bool m_useSparse = false;
    static constexpr size_t kSparseThreshold = 96;
    // Atualização de posto baixo sobre a fatoração base (ver tryLowRankUpdate).
    Eigen::MatrixXd m_baseAdmittance;               // A da última fatoração completa
    bool m_baseValid = false;
    std::vector<uint8_t> m_rowChanged;              // linhas de A - A_base não nulas (só as escritas mudam)
    Eigen::MatrixXd m_baseColumns;                  // colunas de B_base⁻¹ já resolvidas (base esparsa)
    std::vector<int32_t> m_baseColumnSlot;          // por linha: a coluna dela em m_baseColumns, ou -1
    Eigen::Index m_baseColumnCount = 0;
    static constexpr Eigen::Index kBaseColumnCap = 64;
    Eigen::VectorXd m_baseColumnUnit;
    std::vector<Eigen::Index> m_updateRows;         // R
    Eigen::MatrixXd m_updateV;                      // k x n: (Dr·Δ·Dc)[R,:]
    Eigen::MatrixXd m_updateZ;                      // n x k: B_base⁻¹·U
    std::optional<Eigen::PartialPivLU<Eigen::MatrixXd>> m_updateCapacitance; // I + V·Z
    Eigen::MatrixXd m_baseInverse;                  // B_base⁻¹ (só base densa)
    Eigen::VectorXd m_updateProjected, m_updateCorrection; // buffers do solve()
    uint64_t m_updatesSinceBase = 0;
    uint64_t m_staleStreak = 0;                     // linhas paradas somadas, atualização a atualização
    static constexpr uint64_t kStaleRowBudget = 600; // ~uma fatoração (3 linhas por 200 atualizações)
    std::vector<uint8_t> m_rowTouchedSinceFactor;   // linhas escritas por replaceStamp desde a última factor()
    bool m_untrackedAdmittanceWrite = true;         // admittance() escrita direta: varre tudo
    bool m_updateNeedsCheck = false;
    uint64_t m_fullFactorizations = 0;
    uint64_t m_lowRankUpdates = 0;
    std::unordered_map<uint32_t, StampContribution> m_stamps;
    std::unordered_map<uint32_t, StampContribution> m_pendingStamps;
    bool m_admittanceChanged = true;
    bool m_currentChanged = true;
    bool m_singular = false;
    bool m_direct = false; // ver tryDirect()
    double m_lastRcond = 0.0;
};

} // namespace lasecsimul::simulation
