FROM python:3.11-slim

WORKDIR /app

# PostgreSQL için gerekli kütüphaneleri ve build araçlarını yükle
RUN apt-get update && apt-get install -y \
    gcc \
    python3-dev \
    libpq-dev \
    && rm -rf /var/lib/apt/lists/*

# Bağımlılıkları yükle
COPY requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt

# Kaynak kodu kopyala
COPY main.py .

# Python çıktılarının anında görünmesi için (loglama)
ENV PYTHONUNBUFFERED=1

CMD ["python", "main.py"]