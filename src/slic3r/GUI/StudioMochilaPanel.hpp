#pragma once

// Studio dos Mochileiros 1.12.06 - a aba "Mochila de Nerd 3D" no alto, junto de Preparação, Pré-visualizar, Dispositivo,
// Projeto e Calibração (Hugo, 16/12/2026). Junta o que é da marca: a versão (para o cliente dizer qual usa), a fila deste
// computador, as contas ligadas e a ajuda.
//
// A fila deste computador é para quem só tem o fatiador, sem o portal: vai pondo placas fatiadas na fila e manda depois.
// Cada item é o .gcode.3mf da placa, guardado na pasta de dados do Studio, e a fila sobrevive a fechar o programa
// (fila.json na mesma pasta). Fica só neste computador e não precisa da Fábrica.
//
// 1.12.07: "Avisar quando esta impressora terminar". Não manda sem ninguém olhar de propósito: a peça que acabou está na
// mesa, e só a pessoa sabe se já tirou.
//
// 1.12.08 (Hugo, 18/12/2026: "tem que daqui mandar direto para impressora... não voltar para o fatiador"):
// - a aba ficou em três partes: Fila deste computador, Contas e impressoras, Versão e ajuda;
// - cada linha da fila é um cartão (miniatura, para que modelo foi fatiada, tempo, gramas, cores, em qual impressora
//   está e a situação), e tocar numa linha mostra os detalhes ao lado (ao vivo quando está imprimindo);
// - "Mandar para a impressora" manda o arquivo já fatiado direto (PrintJob sem passar pela Preparação, como a
//   calibração faz): só as impressoras do mesmo modelo do arquivo, as cores na AMS e as opções de sempre.

#include <map>
#include <memory>
#include <string>
#include <vector>

#include <wx/panel.h>
#include <wx/scrolwin.h>

class wxStaticText;
class wxStaticBitmap;
class wxSizer;
class wxBoxSizer;
class wxChoice;
class wxCheckBox;
class wxTimer;
class wxGauge;
class wxButton;
class wxNotebook;
class wxSimplebook;

namespace Slic3r { namespace GUI {

class Plater;

class StudioMochilaPanel : public wxScrolledWindow
{
public:
    explicit StudioMochilaPanel(wxWindow* parent);
    ~StudioMochilaPanel() override;

    // Põe a placa atual (já fatiada) na fila deste computador. Devolve false e avisa quando não deu.
    // id_novo: devolve o id do item e não mostra o aviso (o Imprimir como Mochileiro manda em seguida)
    static bool por_na_fila(Plater* plater, std::string* id_novo = nullptr);
    // 1.12.09: abre o "Mandar para a impressora" da fila para o item, com a impressora já escolhida
    static void mandar_agora(const std::string& id, const std::string& preferida);
    // Avisa a aba aberta (se houver) que a fila, as contas, as horas ou a versão mudaram.
    static void avisar();

    void atualizar();

    struct Filamento {
        int id = 0;               // 1, 2, ... (como no slice_info do arquivo)
        std::string tipo, cor;    // "PLA", "#FF0000"
        double gramas = 0;
    };
    struct Item {
        std::string id, nome, arquivo, config, png, criado_em, mandado_em;
        int placa = 1;
        // Do arquivo fatiado
        std::string modelo_id;    // printer_model_id do arquivo (ex.: N2S = A1); vazio quando não sabe
        std::string bico;         // "0.4"
        int mesa = 0;             // BedType do Orca
        int tempo_s = 0;
        double gramas = 0;
        std::vector<Filamento> filamentos;
        // Do envio
        std::string impressora_id, impressora_nome;
        std::string situacao;     // "" (na fila), "mandando", "imprimindo", "terminou", "erro"
        std::string erro, terminou_em;
    };

    static std::vector<Item> ler();
    static void gravar(const std::vector<Item>& itens);
    static std::string pasta();
    // Lê do .gcode.3mf o que interessa para a fila (modelo, tempo, gramas, cores, miniatura).
    static void ler_do_arquivo(Item& it);
    static std::string nome_do_modelo(const std::string& modelo_id);
    static std::string tempo_na_tela(int segundos);

    // Mudança de situação de um item (envio terminou, deu erro...).
    static void marcar(const std::string& id, const std::string& situacao, const std::string& erro = "");

private:
    struct Linha {
        std::string id;
        wxPanel* painel{nullptr};
        wxStaticText* situacao{nullptr};
        wxStaticText* impressora{nullptr};
        wxGauge* barra{nullptr};
        wxButton* mandar{nullptr};
    };

    wxWindow* montar_fila(wxWindow* pai);
    wxWindow* montar_contas(wxWindow* pai);
    wxWindow* montar_versao(wxWindow* pai);

    void encher_fila(bool forcar = false);
    void atualizar_linhas();
    void escolher(const std::string& id);
    void mostrar_detalhes();
    void mandar(const std::string& id, const std::string& impressora = "");
    void mover(int delta);
    void tirar();
    void limpar_mandadas();
    void por_arquivo();
    void encher_impressoras();
    void vigiar();
    void copiar_para_o_suporte();
    void encher_contas();
    int  posicao(const std::string& id) const;

    wxSimplebook*         m_abas{nullptr};
    std::vector<wxPanel*> m_botoes_aba;   // 1.12.09: as abas grandes (a escolhida em laranja)
    void                  escolher_aba(int i);

    // Fila
    wxScrolledWindow* m_lista{nullptr};
    wxBoxSizer*       m_lista_sizer{nullptr};
    wxStaticText*     m_resumo{nullptr};
    std::vector<Item>  m_itens;
    std::vector<Linha> m_linhas;
    std::string        m_assinatura;   // muda quando a lista (não a situação) muda: aí remonta os cartões
    std::string        m_escolhido;

    // Detalhes
    wxPanel*        m_det{nullptr};
    wxStaticText*   m_det_titulo{nullptr};
    wxStaticBitmap* m_det_foto{nullptr};
    wxStaticText*   m_det_situacao{nullptr};
    wxGauge*        m_det_barra{nullptr};
    wxStaticText*   m_det_info{nullptr};
    wxStaticText*   m_det_vivo{nullptr};
    wxButton*       m_det_mandar{nullptr};
    wxButton*       m_det_pausar{nullptr};
    wxButton*       m_det_parar{nullptr};
    wxButton*       m_det_dispositivo{nullptr};
    std::string     m_det_foto_de;

    // Aviso quando terminar
    wxChoice*   m_imp_aviso{nullptr};
    wxCheckBox* m_aviso_livre{nullptr};
    wxTimer*    m_vigia{nullptr};
    wxTimer*    m_vivo{nullptr};
    std::vector<std::string> m_imp_ids;
    bool        m_estava_imprimindo{false};
    bool        m_perguntando{false};

    // Contas e versão
    wxStaticText* m_contas_portal{nullptr};
    wxStaticText* m_contas_bambu{nullptr};
    wxStaticText* m_contas_impressoras{nullptr};
    wxButton*     m_bambu_ligar{nullptr};
    wxButton*     m_bambu_desligar{nullptr};
    // 1.12.09: as listas que mudam (contas Bambu, contas Anycubic, impressoras das outras marcas)
    wxPanel*      m_contas_painel{nullptr};
    wxBoxSizer*   m_bambu_contas{nullptr};
    wxBoxSizer*   m_any_contas{nullptr};
    wxBoxSizer*   m_rede_lista{nullptr};
    wxStaticText* m_marcas_resumo{nullptr};
    void ligar_anycubic();
    void ligar_impressora();
    void outra_conta_bambu();
    wxStaticText* m_versao{nullptr};
    wxStaticText* m_versao_situacao{nullptr};
    wxStaticText* m_ajustes{nullptr};
};

}} // namespace Slic3r::GUI
