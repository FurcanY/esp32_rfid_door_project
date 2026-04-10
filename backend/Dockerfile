FROM python:3.11-slim

WORKDIR /app

# ca-certificates eklemek SSL hatalarını önlemek için önemlidir
RUN apt-get update && apt-get install -y \
    gcc \
    python3-dev \
    libpq-dev \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/*

COPY requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt

COPY main.py .

ENV PYTHONUNBUFFERED=1

CMD ["python", "main.py"]