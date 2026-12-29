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

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <wx/panel.h>
#include <wx/scrolwin.h>

class wxStaticText;
class wxStaticBitmap;
class wxSizer;
class wxBoxSizer;
class StudioEscolha;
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
    // 1.12.13: abre a aba Mochila de Nerd 3D já em Conexões (a linha do Dispositivo leva para cá)
    static void abrir_conexoes();
    // 1.12.16: abre em Pedidos na Mochila de Nerd, com este pedido escolhido
    static void abrir_pedidos(int pedido = 0);
    ~StudioMochilaPanel() override;

    // Põe a placa atual (já fatiada) na fila deste computador. Devolve false e avisa quando não deu.
    // id_novo: devolve o id do item e não mostra o aviso (o Imprimir como Mochileiro manda em seguida)
    // 1.12.10: quantidade = cópias da mesma placa, que andam juntas (grupo) na fila; ids devolve todas
    static bool por_na_fila(Plater* plater, std::string* id_novo = nullptr, int quantidade = 1, std::vector<std::string>* ids = nullptr);
    // 1.12.15 (Hugo, 21/12/2026: "fatiar todas as mesas e mandar de uma vez só"): várias placas (já fatiadas) num grupo
    // só da fila, cada uma com o seu arquivo e as cópias. calado = não mostra o aviso (o Imprimir como Mochileiro manda
    // em seguida). Devolve false e avisa quando não deu.
    static bool por_placas_na_fila(Plater* plater, const std::vector<int>& placas, int quantidade, std::vector<std::string>* ids,
                                   bool calado);
    // 1.12.10: manda itens da fila ao portal numa ordem só (Imprimir agora com as cópias) e acompanha cada mesa
    //   alvo "estas" (na impressora serie) ou "qualquer" (a primeira livre com a cor)
    // 1.12.15: com arquivo_todas (o projeto todo fatiado), vão todas as placas do grupo numa ordem só; placas_fora tira
    //   as desmarcadas ("[[2,3]]") e cada mesa da resposta volta para o item da mesma placa.
    static void mandar_ao_portal(const std::vector<std::string>& ids, const std::string& alvo, const std::string& serie,
                                 std::function<void(bool, std::string)> fim, const std::string& arquivo_todas = "",
                                 const std::string& placas_fora = "");
    // 1.12.10: manda um item direto para uma impressora deste computador, sem abrir a janela (cores pela AMS mais perto).
    // Devolve o motivo quando não deu.
    static std::string mandar_direto(const std::string& id, const std::string& chave);
    // 1.12.10: várias cópias deste computador: a primeira na preferida e, com dividir, as outras nas livres do mesmo
    // modelo; o que sobra fica na fila. Devolve o resumo.
    static std::string mandar_varias_aqui(const std::vector<std::string>& ids, const std::string& preferida, bool dividir);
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
        // 1.12.10
        std::string grupo;                 // as cópias da mesma placa (Quantidade) andam juntas
        int lote_portal = 0;               // a ordem no portal, quando foi pela Fila da Farm
        int tarefa_portal = 0;             // a mesa desta cópia na Farm
        std::string farm_estado, farm_msg; // a situação da mesa na Farm (espera, imprimindo...) e o recado dela
        int farm_pct = 0;
        // 1.12.27: impressão que terminou nesta fila espera o "✓ Está ok" (mesa limpa) para virar Concluída
        bool confirmada = true;
        std::string nome_placa;   // 1.12.27: o nome que a placa tem no Studio (vazio = placa sem nome)
    };

    // 1.12.27 (Hugo): o nome que vai para a impressora e para o portal: projeto - nome da placa, ou projeto_plate_N
    static std::string nome_do_envio(const std::string& projeto, const std::string& nome_placa, int placa);
    static std::string nome_do_envio(const Item& it) { return nome_do_envio(it.nome, it.nome_placa, it.placa); }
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
        bool copia{false};   // 1.12.10: linha de uma cópia dentro do grupo aberto
    };

    wxWindow* montar_fila(wxWindow* pai);
    wxWindow* montar_contas(wxWindow* pai);
    wxWindow* montar_versao(wxWindow* pai);

    void encher_fila(bool forcar = false);
    int  placas_do_grupo(const std::string& grupo) const;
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
    // 1.12.10: cada unidade da lista é um item solto ou um grupo de cópias (índices em m_itens)
    std::vector<std::vector<int>> unidades() const;
    int  unidade_de(const std::string& id) const;
    void mover_unidade(int de, int para);
    void ligar_arrasto(wxWindow* w, const std::string& id);
    void consultar_farm();
    std::set<std::string> m_abertos;      // grupos abertos na lista
    long long             m_farm_quando{0};
    bool                  m_farm_pedindo{false};
    std::string           m_arrastando;   // a linha que está sendo arrastada (id ou "G:grupo")

    wxSimplebook*         m_abas{nullptr};
    std::vector<wxPanel*> m_botoes_aba;   // 1.12.09: as abas grandes (a escolhida em laranja)
    void                  escolher_aba(int i);
    // 1.12.20 (Hugo, 22/12/2026: "poderia ter um botão atualizar ... ou em todas as abas"): busca de novo só a aba aberta
    wxStaticText*         m_atualizado{nullptr};
    wxButton*             m_bt_atualizar{nullptr};
    wxTimer*              m_minuto{nullptr};
    bool                  m_atualizando{false};
    void                  atualizar_aba_aberta();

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
    wxButton*       m_det_portal{nullptr};
    wxButton*       m_det_pausar{nullptr};
    wxButton*       m_det_parar{nullptr};
    wxButton*       m_det_dispositivo{nullptr};
    std::string     m_det_foto_de;

    // Aviso quando terminar
    StudioEscolha*   m_imp_aviso{nullptr};
    wxCheckBox* m_aviso_livre{nullptr};
    wxTimer*    m_vigia{nullptr};
    wxTimer*    m_vivo{nullptr};
    std::vector<std::string> m_imp_ids;
    bool        m_estava_imprimindo{false};
    bool        m_perguntando{false};

    // Conexões (1.12.09: cartões; m_bambu_contas guarda os cartões de todas as conexões)
    wxPanel*      m_contas_painel{nullptr};
    wxBoxSizer*   m_bambu_contas{nullptr};
    std::string   m_conexoes_assinatura;
    bool          m_conexoes_montadas{false};
    void ligar_anycubic();
    void ligar_impressora();
    void outra_conta_bambu();
    wxStaticText* m_versao{nullptr};
    wxStaticText* m_versao_situacao{nullptr};
    wxStaticText* m_ajustes{nullptr};
};

}} // namespace Slic3r::GUI
