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
class wxChoice;
class wxSpinCtrl;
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

    // Abre para a placa atual (o botão só chama com a placa fatiada).
    static void abrir(Plater* plater, Modo modo);

    StudioOrdemDialog(Plater* plater, Modo modo);

protected:
    void on_dpi_changed(const wxRect& suggested_rect) override;

private:
    struct Imp  { std::string chave, nome, modelo, estado; bool online{false}; };
    struct Item { std::string id, nome; };
    struct Cor  { std::string chave, rotulo; wxChoice* escolha{nullptr}; };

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
    std::vector<std::string> m_chaves_marcaveis;   // as impressoras do m_lista, na ordem

    wxRadioButton* m_r_agora{nullptr};
    wxRadioButton* m_r_nova{nullptr};
    wxRadioButton* m_r_juntar{nullptr};
    wxSimplebook*  m_paginas{nullptr};
    wxStaticText*  m_titulo{nullptr};

    // Imprimir agora
    wxRadioButton* m_ag_qualquer{nullptr};
    wxRadioButton* m_ag_esta{nullptr};
    wxChoice*      m_ag_imp{nullptr};
    wxSpinCtrl*    m_ag_copias{nullptr};

    // Nova ordem
    wxScrolledWindow* m_nova{nullptr};
    wxTextCtrl*    m_nome{nullptr};
    wxChoice*      m_origem{nullptr};
    wxTextCtrl*    m_busca{nullptr};
    wxChoice*      m_cliente{nullptr};
    wxChoice*      m_pedido{nullptr};
    wxSizer*       m_linha_cliente{nullptr};
    wxSizer*       m_linha_pedido{nullptr};
    wxSpinCtrl*    m_copias{nullptr};
    wxChoice*      m_posicao{nullptr};
    wxChoice*      m_mesa{nullptr};
    wxChoice*      m_loop{nullptr};
    wxSpinCtrl*    m_esfriar{nullptr};
    wxSizer*       m_caixa_cores{nullptr};
    wxCheckBox*    m_sem_fluxo{nullptr};
    wxCheckBox*    m_sem_linha{nullptr};
    wxCheckBox*    m_sem_foto{nullptr};
    wxCheckBox*    m_sem_nivel{nullptr};
    wxChoice*      m_onde{nullptr};
    wxChoice*      m_grupo{nullptr};
    wxCheckListBox* m_lista{nullptr};
    wxChoice*      m_como{nullptr};
    wxStaticText*  m_dica_como{nullptr};

    // Juntar
    wxChoice*      m_ordem{nullptr};
    wxSpinCtrl*    m_j_copias{nullptr};

    wxStaticText*  m_aviso{nullptr};
    Button*        m_enviar{nullptr};
    Button*        m_cancelar{nullptr};

    Modo modo() const;
    void montar_agora(wxWindow* pai);
    void montar_nova(wxWindow* pai);
    void montar_juntar(wxWindow* pai);
    void ler_cores_da_placa();
    void encher(const std::string& corpo);
    void buscar_clientes();
    void atualizar();
    void enviar();
};

}} // namespace Slic3r::GUI

#endif
