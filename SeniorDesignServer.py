from datetime import datetime

from fastapi import FastAPI
from pydantic import BaseModel

app = FastAPI()


class Reading(BaseModel):
    temperature_c: float
    humidity_pct: float | None = None
    ph: float | None = None
    dissolved_oxygen: float | None = None


@app.get("/")
def health():
    return {"status": "server is up"}


@app.post("/ingest/{buoy_id}")
def ingest(buoy_id: str, r: Reading):
    print(f"{datetime.now():%H:%M:%S} {buoy_id}: {r.model_dump()}")
    return {"ok": True}


if __name__ == "__main__":
    import uvicorn
    uvicorn.run(app, host="0.0.0.0", port=8000)