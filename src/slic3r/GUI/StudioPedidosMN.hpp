#ifndef slic3r_GUI_StudioPedidosMN_hpp_
#define slic3r_GUI_StudioPedidosMN_hpp_

// Studio dos Mochileiros 1.12.16 (Hugo, 21/12/2026: "Imprimir na Mochila de Nerd vai abrir um pedido com o g-code
// dentro... ele vai poder adicionar itens no pedido dele ou mandar para outro pedido... o status será em montagem até
// que ele diga enviar e gerar o pedido para orçamento").
//
// O pedido em montagem mora no portal (studio_pedidos_mn), fora dos pedidos da Mochila: só no "Enviar para orçamento"
// ele vira o pedido de serviço de verdade na Conta Mestre. Aqui ficam a aba "Pedidos na Mochila de Nerd" (dentro de
// Mochila de Nerd 3D) e as idas ao portal que a janela Imprimir como Mochileiro também usa.

#include <functional>
#include <string>
#include <set>
#include <utility>
#include <vector>

#include <wx/panel.h>

class wxListBox;
class wxStaticText;
class wxBoxSizer;
class wxScrolledWindow;

namespace Slic3r { namespace GUI {

namespace StudioMN {
// fim(ok, corpo): ok = o portal respondeu; corpo = o JSON, ou o motivo em português quando não respondeu
void get(const std::string& caminho, std::function<void(bool, std::string)> fim);
void post_json(const std::string& caminho, const std::string& corpo, std::function<void(bool, std::string)> fim);
void post_arquivo(const std::string& caminho, const std::string& arquivo, const std::string& nome_arquivo,
                  const std::vector<std::pair<std::string, std::string>>& campos, std::function<void(bool, std::string)> fim,
                  std::function<void(size_t, size_t)> progresso = {});   // 1.12.20: (bytes enviados, total), já na tela
// 1.12.17 (Hugo, 21/12/2026: "quando der erro, carregar uma tela pedindo para enviar a mensagem de erro para o portal"):
// a janela "Não deu para imprimir" com o botão Mandar o erro para o portal (vai junto o registro do Studio). Uma por vez.
void oferecer_erro(const std::string& contexto, const std::string& mensagem, const std::string& impressora);
// "2026-12-28" <-> "28/12/2026"
std::string data_br(const std::string& iso);
std::string data_iso(const std::string& br);
} // namespace StudioMN

class StudioPedidosMN : public wxPanel
{
public:
    explicit StudioPedidosMN(wxWindow* pai);
    ~StudioPedidosMN() override;
    void recarregar();
    // 1.12.20: o ⟳ Atualizar da aba avisa quando terminou de buscar
    void recarregar(std::function<void()> fim);
    // A janela Imprimir como Mochileiro avisa quando pôs um item, para a aba já mostrar o pedido.
    static void avisar_que_mudou(int pedido = 0);

private:
    wxScrolledWindow* m_cartoes{nullptr};   // 1.12.20: os pedidos em cartões (Em aberto / Já enviados)
    wxBoxSizer*       m_cart{nullptr};
    std::set<std::string> m_fechados;       // os grupos de placas fechados (▸) pelo nome do projeto
    std::vector<std::function<void()>> m_depois;
    wxScrolledWindow* m_detalhe{nullptr};
    wxBoxSizer*       m_det{nullptr};
    wxStaticText*     m_estado{nullptr};
    std::string       m_corpo;            // a última resposta de /mochila/pedidos
    std::vector<int>  m_ids;
    int               m_escolhido{0};
    bool              m_buscando{false};

    void encher();
    void mostrar();
    void acao(const std::string& corpo_json, bool recarregar_depois = true);
};

}} // namespace Slic3r::GUI

#endif
