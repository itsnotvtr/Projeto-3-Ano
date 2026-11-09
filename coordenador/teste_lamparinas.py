"""
Coordenador do teste sequencial das lamparinas (1 nó por lamparina, 2
lâmpadas por relé).

Manda o RPC "testar" a UM nó de cada vez, na ordem dada, via API REST do
ThingsBoard. Um nó por vez porque as lamparinas ficam na mesma sala e o
BH1750 de um nó enxerga a luz dos outros: se dois testassem juntos, o
delta de lux de um incluiria o do outro.

Uso:
    export TB_USER=...  TB_PASS=...          # credenciais do ThingsBoard
    python teste_lamparinas.py calibrar --nos no01,no02,no03,no04
    python teste_lamparinas.py testar   --nos no01,no02,no03,no04

`--nos` são os NOMES dos dispositivos no ThingsBoard, na ordem do teste.

calibrar: rode UMA vez, com as duas lâmpadas de cada lamparina boas e a
          sala sem ninguém. Guarda o delta de lux de referência de cada nó
          (mediana de 3 medições) em calibracao.json.
testar:   usa essa referência; cada nó devolve OK / PARCIAL / FALHA_TOTAL.
          Se o resultado não for OK, repete até 3 medições e vale a maioria
          (evita alarme falso por uma nuvem passando).

Só usa a biblioteca padrão do Python.
"""
from __future__ import annotations

import argparse
import json
import os
import statistics
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from collections import Counter

# Status que não dizem nada sobre a lâmpada: medição inválida, repete.
TRANSITORIOS = {"OCUPADO", "INSTAVEL", "ERRO_SENSOR"}


class ThingsBoard:
    def __init__(self, url: str, usuario: str, senha: str):
        self.url = url.rstrip("/")
        self.token = self._requisita(
            "POST", "/api/auth/login", {"username": usuario, "password": senha}, auth=False
        )["token"]

    def _requisita(self, metodo, caminho, corpo=None, auth=True, timeout=30):
        dados = json.dumps(corpo).encode() if corpo is not None else None
        req = urllib.request.Request(self.url + caminho, data=dados, method=metodo)
        req.add_header("Content-Type", "application/json")
        if auth:
            req.add_header("X-Authorization", f"Bearer {self.token}")
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            texto = resp.read().decode()
        return json.loads(texto) if texto else {}

    def id_dispositivo(self, nome: str) -> str:
        r = self._requisita("GET", "/api/tenant/devices?deviceName=" + urllib.parse.quote(nome))
        return r["id"]["id"]

    def testar(self, id_disp: str, ref: float, timeout_ms=60000) -> dict:
        corpo = {"method": "testar", "params": {"ref": ref}, "timeout": timeout_ms}
        try:
            return self._requisita("POST", f"/api/rpc/twoway/{id_disp}", corpo,
                                   timeout=timeout_ms / 1000 + 10)
        except urllib.error.HTTPError as e:
            if e.code != 404:
                raise
            # ThingsBoard mais antigo
            return self._requisita("POST", f"/api/plugins/rpc/twoway/{id_disp}", corpo,
                                   timeout=timeout_ms / 1000 + 10)


def mede(tb: ThingsBoard, id_disp: str, ref: float, tentativas=4) -> dict:
    """Uma medição válida (descarta OCUPADO/INSTAVEL/ERRO_SENSOR e repete)."""
    ultimo = {}
    for _ in range(tentativas):
        try:
            ultimo = tb.testar(id_disp, ref)
        except (urllib.error.URLError, TimeoutError) as e:
            ultimo = {"status": "SEM_RESPOSTA", "erro": str(e)}
            time.sleep(3)
            continue
        if ultimo.get("status") not in TRANSITORIOS:
            return ultimo
        time.sleep(3)
    return ultimo


def calibra(tb, nos, pausa, arquivo):
    cal = {}
    for no in nos:
        id_disp = tb.id_dispositivo(no)
        deltas = []
        for _ in range(3):
            r = mede(tb, id_disp, 0.0)
            if r.get("status") == "SEM_REFERENCIA":
                deltas.append(float(r["delta"]))
            else:
                print(f"  {no}: medição inválida ({r.get('status')}), ignorada")
            time.sleep(pausa)
        if len(deltas) < 2:
            sys.exit(f"{no}: medições válidas insuficientes para calibrar ({deltas})")
        cal[no] = round(statistics.median(deltas), 1)
        print(f"{no}: deltas={deltas} -> referência {cal[no]} lx")
        if cal[no] <= 5:
            print(f"  ATENÇÃO: delta muito baixo em {no}. As lâmpadas estão acendendo e o "
                  "sensor enxerga a lamparina?")
    with open(arquivo, "w") as f:
        json.dump(cal, f, indent=2)
    print(f"Calibração salva em {arquivo}")


def testa(tb, nos, pausa, arquivo):
    try:
        with open(arquivo) as f:
            cal = json.load(f)
    except FileNotFoundError:
        sys.exit(f"{arquivo} não existe. Rode 'calibrar' primeiro.")

    problemas = 0
    print(f"{'nó':8} {'status':14} {'delta':>8} {'ref':>8} {'razão':>6}")
    for no in nos:
        if no not in cal:
            print(f"{no:8} sem calibração, pulado")
            problemas += 1
            continue
        id_disp = tb.id_dispositivo(no)
        r = mede(tb, id_disp, cal[no])
        medidas = [r]
        if r.get("status") != "OK":
            # confirma: 3 medições, vale a maioria
            for _ in range(2):
                time.sleep(pausa)
                medidas.append(mede(tb, id_disp, cal[no]))
            votos = Counter(m.get("status") for m in medidas)
            status = votos.most_common(1)[0][0]
            r = next(m for m in medidas if m.get("status") == status)
        if r.get("status") != "OK":
            problemas += 1
        print(f"{no:8} {r.get('status', '?'):14} {r.get('delta', 0):8.1f} "
              f"{r.get('ref', 0):8.1f} {r.get('ratio', 0):6.2f}")
        time.sleep(pausa)

    legenda = {"PARCIAL": "uma das duas lâmpadas não acende (não dá para saber qual)",
               "FALHA_TOTAL": "nenhuma lâmpada acende (lâmpadas, relé ou fiação)"}
    print("\n" + ("Tudo OK." if problemas == 0 else f"{problemas} nó(s) com problema."))
    for linha in legenda.items():
        print(f"  {linha[0]}: {linha[1]}")
    return problemas


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    ap.add_argument("modo", choices=["calibrar", "testar"])
    ap.add_argument("--nos", required=True, help="nomes dos dispositivos, em ordem (ex.: no01,no02)")
    ap.add_argument("--url", default=os.environ.get("TB_URL", "http://localhost:8080"))
    ap.add_argument("--cal", default=os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                  "calibracao.json"))
    ap.add_argument("--pausa", type=float, default=5.0,
                    help="segundos entre nós/medições (deixa a luz da lamparina anterior apagar)")
    a = ap.parse_args()

    usuario, senha = os.environ.get("TB_USER"), os.environ.get("TB_PASS")
    if not usuario or not senha:
        sys.exit("Defina TB_USER e TB_PASS no ambiente (não coloque senha no código).")

    tb = ThingsBoard(a.url, usuario, senha)
    nos = [n.strip() for n in a.nos.split(",") if n.strip()]
    if a.modo == "calibrar":
        calibra(tb, nos, a.pausa, a.cal)
    else:
        sys.exit(1 if testa(tb, nos, a.pausa, a.cal) else 0)


if __name__ == "__main__":
    main()
