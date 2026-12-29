#ifndef slic3r_GUI_StudioImprimirDialog_hpp_
#define slic3r_GUI_StudioImprimirDialog_hpp_

// Studio dos Mochileiros 1.12.09 (Hugo, 18/12/2026: "o botão Mochila de Nerd deve chamar Imprimir como Mochileiro...
// pode carregar uma tela igual à do Imprimir placa, mas com as opções de portal e local").
//
// A janela segue o molde do "Enviar trabalho de impressão" do Orca (miniatura, nome, tempo, gramas, impressora,
// filamentos) e no alto escolhe ONDE imprimir:
//   - Portal Mochila de Nerd (Fábrica): as impressoras vêm de /api/v1/farm/opcoes; "Como vai" = Imprimir agora (nesta
//     impressora ou na primeira livre), Nova ordem de serviço ou Juntar a uma ordem (abrem a janela de ordem);
//   - Este computador: Bambu da conta ligada, Anycubic e as da rede; "Como vai" = Mandar agora (abre o mapa de cores da
//     fila) ou Pôr na fila deste computador.
// O Imprimir placa fica o do Orca, sem nada nosso.

#include <string>
#include <vector>

#include "GUI_Utils.hpp"
#include <wx/scrolwin.h>

class wxStaticText;
class StudioEscolha;
class wxSpinCtrl;
class wxBoxSizer;
class wxStaticBitmap;
class wxCheckListBox;
class wxTextCtrl;
class wxFlexGridSizer;
class Button;

namespace Slic3r { namespace GUI {

class Plater;

class StudioImprimirDialog : public DPIDialog
{
public:
    // 1.12.15 (Hugo, 21/12/2026: "fatiar todas as mesas e mandar de uma vez só"): todas = já abre em Placas: Todas
    static void abrir(Plater* plater, bool todas = false);
    StudioImprimirDialog(Plater* plater, bool todas = false);
    // 1.12.15: a janelinha "Fatiando as placas que faltam" (uma linha por placa), enquanto o Studio fatia o projeto todo
    static void fatiando(Plater* plater);
    static void fim_do_fatiando();
    // 1.12.21 (Hugo, 23/12/2026: "deseja limpar a mesa agora e enviar?"): a pergunta da mesa ainda com a peça.
    // Devolve 1 = Mesa limpa, mandar agora; 2 = Abrir na Fila da Farm (já abre o navegador); 0 = Cancelar.
    static int perguntar_mesa_limpa(wxWindow* pai, const std::string& impressora, const std::string& ultima,
                                    const std::string& terminou_em, const std::string& o_que, bool pode_limpar);

protected:
    void on_dpi_changed(const wxRect& suggested_rect) override;
    void ajustar_altura();

private:
    struct Imp { std::string chave, nome, situacao; bool livre{false}; bool suja{false}; std::string ultima, terminou; };
    std::string      m_mesa_limpa_de;   // 1.12.21: a impressora cuja mesa já foi marcada limpa nesta janela

    Plater*          m_plater{nullptr};
    int              m_placa{1};
    // 1.12.15: as placas com peça, o tempo, as gramas e se já estão fatiadas
    bool             m_todas{false};
    std::vector<int> m_placas_idx;
    std::vector<int> m_tempo_placa;
    std::vector<double> m_gramas_placa;
    std::vector<bool> m_fatiada;
    wxCheckListBox*  m_placas{nullptr};
    wxScrolledWindow* m_rolo{nullptr};   // 1.12.18: o meio da janela rola
    Button*          m_bt_esta{nullptr};
    Button*          m_bt_todas{nullptr};
    wxStaticText*    m_nome{nullptr};
    wxStaticText*    m_resumo{nullptr};
    std::vector<int> placas_marcadas() const;
    bool             faltam_fatiar() const;
    void             trocar_placas(bool todas);
    std::string      m_projeto;
    bool             m_portal{true};
    bool             m_chegou{false};
    bool             m_pode{false};
    bool             m_enviando{false};
    std::string      m_erro_portal;
    std::vector<Imp> m_imps_portal, m_imps_local;
    // 1.12.13 (Hugo 20/12/2026, "deve listar as impressoras do tipo fatiado"): só entram as do modelo do arquivo
    std::string      m_modelo_id, m_modelo_nome;
    std::string      m_fora_portal, m_fora_local;
    int              m_n_fora_portal{0}, m_n_fora_local{0};
    bool             serve(const std::string& modelo_id, const std::string& modelo_nome) const;

    Button*       m_bt_portal{nullptr};
    Button*       m_bt_local{nullptr};
    // 1.12.16 (Hugo, 21/12/2026: "Minha Fábrica na Plataforma, Este computador, Imprimir na Mochila de Nerd"): o 3º jeito
    // põe o arquivo fatiado num pedido em montagem para a Mochila de Nerd imprimir (StudioPedidosMN)
    Button*       m_bt_mochila{nullptr};
    bool          m_mochila{false};
    wxStaticText* m_r_imp{nullptr};
    wxStaticText* m_r_como{nullptr};
    wxBoxSizer*   m_dir{nullptr};
    wxBoxSizer*   m_caixa_mn{nullptr};
    wxFlexGridSizer* m_mn_grade{nullptr};
    wxTextCtrl*   m_mn_recado{nullptr};
    std::vector<StudioEscolha*>   m_mn_escolhas;
    std::vector<std::string> m_mn_fil;      // "Cor 1 - PLA #FFFFFF", uma por filamento do arquivo
    std::vector<int>         m_mn_ext;      // o número do filamento de cada linha de m_mn_fil
    bool          m_mn_chegou{false}, m_mn_pedido{false}, m_mn_pode{false};
    std::string   m_mn_texto;
    std::vector<std::string> m_mn_modelos, m_mn_cores;
    std::vector<std::pair<int, std::string>> m_mn_montagem;
    void          trocar_onde(int onde);
    void          pedir_mochila();
    void          encher_mochila(const std::string& corpo);
    void          atualizar_mochila();
    void          confirmar_mochila();
    bool          serve_na_mochila() const;
    StudioEscolha*     m_imp{nullptr};
    StudioEscolha*     m_como{nullptr};
    // 1.12.10 (Hugo, 19/12/2026: "quando eu mandar imprimir ter a opção de colocar a quantidade"): as cópias andam
    // juntas (uma ordem só na Farm, um grupo na fila deste computador)
    wxSpinCtrl*   m_qtd{nullptr};
    StudioEscolha*     m_dividir{nullptr};
    wxStaticText* m_r_dividir{nullptr};
    wxStaticText* m_total{nullptr};
    int           m_tempo_s{0};
    double        m_gramas{0};
    wxStaticText* m_aviso{nullptr};
    wxStaticText* m_dica{nullptr};
    Button*       m_ok{nullptr};

    void montar_local();
    void encher_portal(const std::string& corpo);
    void trocar(bool portal);
    void encher();
    void atualizar();
    void confirmar();
};

}} // namespace Slic3r::GUI

#endif
