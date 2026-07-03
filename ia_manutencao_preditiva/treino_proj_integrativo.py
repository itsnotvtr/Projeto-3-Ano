import pandas as pd
import numpy as np
import torch
import torch.nn as nn
import torch.optim as optim
from torch.utils.data import DataLoader, TensorDataset
from sklearn.model_selection import train_test_split
from sklearn.preprocessing import StandardScaler
from sklearn.utils.class_weight import compute_class_weight
import copy
from sklearn.metrics import classification_report, confusion_matrix, precision_recall_curve
import matplotlib.pyplot as plt
import seaborn as sns


# 1. CONFIGURAÇÃO DA GPU 
device = torch.device("cuda" if torch.cuda.is_available() else "cpu")
print(f"🚀 O treino vai rodar em: {device}")


# 2. CARREGAMENTO E PRÉ-PROCESSAMENTO (COM ENGENHARIA DE FEATURES)
df = pd.read_csv('dataset.csv')

# Binarizar: 0 = OK, 1 = Falha (qualquer tipo de falha vira 1)
df['fault_type'] = (df['fault_type'] > 0).astype(int)

# --- ENGENHARIA DE FEATURES: Criando novos indicadores físicos ---
df['calculated_power'] = df['voltage_levels (Volts)'] * df['current_fluctuations (Amperes)']
df['apparent_resistance'] = df['voltage_levels (Volts)'] / (df['current_fluctuations (Amperes)'] + 1e-5)
df['thermal_stress'] = df['temperature (Celsius)'] / (df['power_consumption (Watts)'] + 1e-5)

X = df.drop(columns=['bulb_number', 'timestamp', 'fault_type'])
y = df['fault_type'].values

colunas_num = [
    'power_consumption (Watts)', 
    'voltage_levels (Volts)', 
    'current_fluctuations (Amperes)', 
    'temperature (Celsius)', 
    'current_fluctuations_env (Amperes)',
    'calculated_power',
    'apparent_resistance',
    'thermal_stress'
]

X = pd.get_dummies(X, columns=['environmental_conditions'], dtype=float)

# Split 80/10/10
X_train, X_temp, y_train, y_temp = train_test_split(X, y, test_size=0.20, random_state=42, stratify=y)
X_val, X_test, y_val, y_test = train_test_split(X_temp, y_temp, test_size=0.50, random_state=42, stratify=y_temp)

scaler = StandardScaler()
X_train[colunas_num] = scaler.fit_transform(X_train[colunas_num])
X_val[colunas_num] = scaler.transform(X_val[colunas_num])
X_test[colunas_num] = scaler.transform(X_test[colunas_num])

X_train_t = torch.tensor(X_train.values, dtype=torch.float32)
y_train_t = torch.tensor(y_train, dtype=torch.long)
X_val_t = torch.tensor(X_val.values, dtype=torch.float32)
y_val_t = torch.tensor(y_val, dtype=torch.long)
X_test_t = torch.tensor(X_test.values, dtype=torch.float32)
y_test_t = torch.tensor(y_test, dtype=torch.long)

train_loader = DataLoader(TensorDataset(X_train_t, y_train_t), batch_size=32, shuffle=True)
val_loader = DataLoader(TensorDataset(X_val_t, y_val_t), batch_size=32, shuffle=False)
test_loader = DataLoader(TensorDataset(X_test_t, y_test_t), batch_size=32, shuffle=False)

# 3. ARQUITETURA OTMIZADA EM FUNIL (64 -> 32 -> 16)
class LampadaMLP(nn.Module):
    def __init__(self, input_size):
        super(LampadaMLP, self).__init__()
        self.fc1 = nn.Linear(input_size, 64)
        self.bn1 = nn.BatchNorm1d(64)
        self.fc2 = nn.Linear(64, 32)
        self.bn2 = nn.BatchNorm1d(32)
        self.fc3 = nn.Linear(32, 16)
        self.bn3 = nn.BatchNorm1d(16)
        self.relu = nn.ReLU()
        self.dropout = nn.Dropout(p=0.1)
        self.out = nn.Linear(16, 2)
        self._init_weights()

    def _init_weights(self):
        for m in self.modules():
            if isinstance(m, nn.Linear):
                if m == self.out:
                    nn.init.xavier_normal_(m.weight)
                else:
                    nn.init.kaiming_normal_(m.weight, mode='fan_in', nonlinearity='relu')
                if m.bias is not None:
                    nn.init.constant_(m.bias, 0)

    def forward(self, x):
        x = self.dropout(self.relu(self.bn1(self.fc1(x))))
        x = self.dropout(self.relu(self.bn2(self.fc2(x))))
        x = self.dropout(self.relu(self.bn3(self.fc3(x))))
        return self.out(x)

model = LampadaMLP(input_size=X_train.shape[1]).to(device)

weights = compute_class_weight('balanced', classes=np.unique(y_train), y=y_train)
criterion = nn.CrossEntropyLoss(weight=torch.tensor(weights, dtype=torch.float32).to(device))
optimizer = optim.Adam(model.parameters(), lr=0.001, weight_decay=1e-5)
scheduler = optim.lr_scheduler.ReduceLROnPlateau(optimizer, mode='max', factor=0.5, patience=10)


# 4. LOOP DE TREINAMENTO
best_acc = 0
melhores_pesos = copy.deepcopy(model.state_dict())


for epoch in range(100):
    model.train()
    train_correct = 0
    train_total = 0
    
    for batch_x, batch_y in train_loader:
        batch_x, batch_y = batch_x.to(device), batch_y.to(device)
        optimizer.zero_grad()
        outputs = model(batch_x)
        loss = criterion(outputs, batch_y)
        loss.backward()
        optimizer.step()
        
        _, predicted = torch.max(outputs.data, 1)
        train_total += batch_y.size(0)
        train_correct += (predicted == batch_y).sum().item()
    
    train_acc = train_correct / train_total
    
    model.eval()
    with torch.no_grad():
        val_correct = 0
        for bx, by in val_loader:
            bx, by = bx.to(device), by.to(device)
            pred = model(bx).argmax(dim=1)
            val_correct += (pred == by).sum().item()
        
        acc_val = val_correct / len(y_val)
        if acc_val > best_acc:
            best_acc = acc_val
            melhores_pesos = copy.deepcopy(model.state_dict())
            
    scheduler.step(acc_val)
    
    if (epoch + 1) % 10 == 0:
        print(f"Época {epoch+1:3d} | Acc Treino: {train_acc:.4f} | Acc Val: {acc_val:.4f}")

# Funçao auxiliar para desenhar matrizes
def salvar_matriz(cm, titulo, arquivo_saida, mapa_cores):
    cm_norm = cm.astype('float') / cm.sum(axis=1)[:, np.newaxis]
    plt.figure(figsize=(7, 5))
    labels = np.array([["{0}\n({1:.1%})".format(c, n) for c, n in zip(row, row_n)] for row, row_n in zip(cm, cm_norm)])
    sns.heatmap(cm, annot=labels, fmt='', cmap=mapa_cores, xticklabels=['Normal', 'Falha'], yticklabels=['Normal', 'Falha'])
    plt.title(titulo)
    plt.ylabel('Realidade (Gabarito)')
    plt.xlabel('Previsão do Modelo')
    plt.tight_layout()
    plt.savefig(arquivo_saida, dpi=300)
    plt.close()

# 5. MATRIZES DE CONFUSÃO DA ETAPA DE TREINO E VALIDAÇÃO
model.load_state_dict(melhores_pesos)
model.eval()

# --- A) Coletar dados do Treino
prob_treino, real_treino = [], []
with torch.no_grad():
    for bx, by in train_loader:
        bx = bx.to(device)
        outputs = model(bx)
        prob = torch.softmax(outputs, dim=1)[:, 1].cpu().numpy()
        prob_treino.extend(prob)
        real_treino.extend(by.numpy())

# --- B) Coletar dados da Validação
prob_val, real_val = [], []
with torch.no_grad():
    for bx, by in val_loader:
        bx = bx.to(device)
        outputs = model(bx)
        prob = torch.softmax(outputs, dim=1)[:, 1].cpu().numpy()
        prob_val.extend(prob)
        real_val.extend(by.numpy())

prob_val = np.array(prob_val)
real_val = np.array(real_val)

# Encontrar o melhor limiar matemático usando a Validação
precisions, recalls, thresholds = precision_recall_curve(real_val, prob_val)
f1_scores = 2 * (precisions * recalls) / (precisions + recalls + 1e-8)
best_threshold = thresholds[np.argmax(f1_scores)]
print(f" Limiar matemático ótimo calculado: {best_threshold:.4f}")

# Gerar Matriz do Treino (usando o limiar ótimo)
preds_treino = (np.array(prob_treino) >= best_threshold).astype(int)
cm_treino = confusion_matrix(real_treino, preds_treino)
salvar_matriz(cm_treino, 'Matriz de Confusão - Etapa de Treino', 'matriz_etapa_treino.png', 'Blues')

# Gerar Matriz da Validação
preds_val = (prob_val >= best_threshold).astype(int)
cm_val = confusion_matrix(real_val, preds_val)
salvar_matriz(cm_val, 'Matriz de Confusão - Etapa de Validação', 'matriz_etapa_validacao.png', 'Purples')

# 6. ETAPA DE TESTE FINAL (DADOS INÉDITOS)
print("\n--- Executando a Etapa de Teste Final ---")
prob_teste, real_teste = [], []

with torch.no_grad():
    for bx, by in test_loader:
        bx = bx.to(device)
        outputs = model(bx)
        prob = torch.softmax(outputs, dim=1)[:, 1].cpu().numpy()
        prob_teste.extend(prob)
        real_teste.extend(by.numpy())

prob_teste = np.array(prob_teste)
real_teste = np.array(real_teste)

# Aplicar o limiar obtido na validação para classificar o teste
preds_teste = (prob_teste >= best_threshold).astype(int)

print(f"\n Relatório de Classificação Oficial (Conjunto de Teste):")
print(classification_report(real_teste, preds_teste, target_names=['0: Normal', '1: Falha']))

# Gerar e salvar a Matriz de Confusão do Teste
cm_teste = confusion_matrix(real_teste, preds_teste)
salvar_matriz(cm_teste, 'Matriz de Confusão - Etapa de Teste Final', 'matriz_etapa_teste.png', 'Greens')
##### aumentar o dataset levando em conta os relatórios