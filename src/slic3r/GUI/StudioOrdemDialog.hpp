#ifndef slic3r_GUI_StudioOrdemDialog_hpp_
#define slic3r_GUI_StudioOrdemDialog_hpp_

// Studio dos Mochileiros 1.12.05 (Hugo, 17/12/2026): o botão "Mochila de Nerd" ao lado do "Imprimir placa".
//
// A Fila da Farm do portal trocou o lote pela ordem de produção, e a janela segue a "Nova ordem de serviço" de lá, nos
// mesmos quatro passos (1 A ordem, 2 Mesa, cores e ajustes, 3 Onde imprimir, 4 Como sai). O "Imprimir agora" cria uma
// ordem avulsa no topo da fila e o "Juntar a uma ordem aberta" põe a placa numa OP que já está na fila. As opções (grupos,
// impressoras, tipos de mesa, loops, filamentos, ordens e pedidos) vêm do portal em /api/v1/farm/opcoes, e o envio vai
// para /api/v1/farm/ordem com os mesmos nomes de campo do formulário da Fila: o portal chama as mesmas funções dela.

#include <string>
#include <vector>

#include "GUI_Utils.hpp"

class wxStaticText;
class wxSizer;
class wxTextCtrl;
class StudioEscolha;
class wxSpinCtrl;
#include <wx/scrolwin.h>
class wxCheckBox;
class wxCheckListBox;
class wxRadioButton;
class wxSimplebook;
#include <wx/scrolwin.h>
class Button;

namespace Slic3r { namespace GUI {

class Plater;

class StudioOrdemDialog : public DPIDialog
{
public:
    enum Modo { Agora = 0, Nova = 1, Juntar = 2 };

    // Abre para a placa atual (o botão só chama com a placa fatiada). Com todas = true (Pré-visualizar em "todas as
    // placas"), a Nova ordem já vem com todas as placas marcadas.
    static void abrir(Plater* plater, Modo modo, bool todas = false);
    // 1.12.07: as placas com peça e se todas elas já estão fatiadas (a Nova ordem com várias placas manda o projeto todo).
    static std::vector<int> placas_com_peca(Plater* plater);
    static bool todas_fatiadas(Plater* plater);

    StudioOrdemDialog(Plater* plater, Modo modo, bool todas = false);

protected:
    void on_dpi_changed(const wxRect& suggested_rect) override;

private:
    struct Imp  { std::string chave, nome, modelo, estado; bool online{false}; };
    struct Item { std::string id, nome; };
    // escolha: 0 = o do arquivo, 1 = por tipo e cor (tipo e corn), 2+ = um filamento exato do cadastro
    struct Cor  { std::string chave, rotulo, tipo_arquivo; StudioEscolha* escolha{nullptr}; StudioEscolha* tipo{nullptr}; StudioEscolha* corn{nullptr}; };

    Plater*        m_plater{nullptr};
    int            m_placa{1};
    std::string    m_nome_projeto;
    bool           m_chegou{false};
    bool           m_pode{false};
    bool           m_enviando{false};
    std::string    m_erro_opcoes;

    std::vector<Imp>         m_imps;
    std::vector<Item>        m_grupos, m_tipos_mesa, m_loops, m_filamentos, m_ordens, m_pedidos, m_clientes;
    std::vector<Cor>         m_cores;
    std::vector<std::string> m_tipos_fil, m_cores_nome;   // tipos de filamento e nomes de cor da conta
    std::vector<int>         m_placas_idx;                // índice (0..) de cada linha do m_placas
    std::vector<std::string> m_chaves_marcaveis;   // as impressoras do m_lista, na ordem

    wxRadioButton* m_r_agora{nullptr};
    wxRadioButton* m_r_nova{nullptr};
    wxRadioButton* m_r_juntar{nullptr};
    wxSimplebook*  m_paginas{nullptr};
    wxStaticText*  m_titulo{nullptr};

    // Imprimir agora
    wxRadioButton* m_ag_qualquer{nullptr};
    wxRadioButton* m_ag_esta{nullptr};
    StudioEscolha*      m_ag_imp{nullptr};
    wxSpinCtrl*    m_ag_copias{nullptr};

    // Nova ordem
    wxScrolledWindow* m_nova{nullptr};
    wxTextCtrl*    m_nome{nullptr};
    StudioEscolha*      m_origem{nullptr};
    wxTextCtrl*    m_busca{nullptr};
    StudioEscolha*      m_cliente{nullptr};
    StudioEscolha*      m_pedido{nullptr};
    wxSizer*       m_linha_cliente{nullptr};
    wxSizer*       m_linha_pedido{nullptr};
    wxSpinCtrl*    m_copias{nullptr};
    StudioEscolha*      m_posicao{nullptr};
    StudioEscolha*      m_mesa{nullptr};
    StudioEscolha*      m_loop{nullptr};
    wxSpinCtrl*    m_esfriar{nullptr};
    wxSizer*       m_caixa_cores{nullptr};
    wxCheckBox*    m_sem_fluxo{nullptr};
    wxCheckBox*    m_sem_linha{nullptr};
    wxCheckBox*    m_sem_foto{nullptr};
    wxCheckBox*    m_sem_nivel{nullptr};
    StudioEscolha*      m_onde{nullptr};
    StudioEscolha*      m_grupo{nullptr};
    wxCheckListBox* m_lista{nullptr};
    // Studio 1.12.25 (Hugo, 27/12/2026): cada placa marcada com a sua quantidade de mesas (o prédio de 36 placas).
    wxScrolledWindow*        m_placas{nullptr};
    std::vector<wxCheckBox*> m_placa_chk;
    std::vector<wxSpinCtrl*> m_placa_qtd;
    Button*        m_fatiar_tudo{nullptr};
    StudioEscolha*      m_como{nullptr};
    wxStaticText*  m_dica_como{nullptr};

    // Juntar
    StudioEscolha*      m_ordem{nullptr};
    wxSpinCtrl*    m_j_copias{nullptr};

    wxStaticText*  m_aviso{nullptr};
    Button*        m_enviar{nullptr};
    Button*        m_cancelar{nullptr};

    Modo modo() const;
    void montar_agora(wxWindow* pai);
    void montar_nova(wxWindow* pai);
    void montar_juntar(wxWindow* pai);
    void ler_cores_da_placa();
    std::vector<int> placas_marcadas() const;
    void encher(const std::string& corpo);
    void buscar_clientes();
    void atualizar();
    void enviar();
};

}} // namespace Slic3r::GUI

#endif
