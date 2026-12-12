"""
Database connector for tissdb.
"""

import json
import urllib.error
import urllib.request


class TissDBConnector:
    """
    A class to handle the connection and data retrieval from the tissdb database.
    """

    def __init__(self, connection_string: str, auth_token: str = "static_test_token", db_name: str = "main_db"):
        """
        Initializes the database connector.

        Args:
            connection_string: The connection string (URL) for the tissdb database.
            auth_token: Bearer token for TissDB authentication.
            db_name: Target database name.
        """
        self._connection_string = connection_string.rstrip("/")
        self._auth_token = auth_token
        self._db_name = db_name
        self._connection = None
        print(f"TissDBConnector initialized with: {connection_string}")

    def connect(self):
        """
        Establishes a connection to the database.
        """
        print("Connecting to tissdb...")
        # Placeholder for actual connection logic
        base_url = self._connection_string if self._connection_string.startswith(("http://", "https://")) else f"http://{self._connection_string}"
        health_url = f"{base_url}/_health"
        req = urllib.request.Request(health_url, method="GET")
        try:
            with urllib.request.urlopen(req, timeout=5) as resp:
                if resp.status != 200:
                    raise ConnectionError(f"TissDB health check returned HTTP {resp.status}")
        except urllib.error.URLError as exc:
            raise ConnectionError(f"Failed to connect to TissDB at {health_url}: {exc}") from exc
        self._connection = {"base_url": base_url, "db_name": self._db_name, "token": self._auth_token}
        print("Connection to tissdb established.")

    def disconnect(self):
        """
        Closes the connection to the database.
        """
        print("Disconnecting from tissdb...")
        # Placeholder for actual disconnection logic
        if isinstance(self._connection, dict):
            self._connection.clear()
        self._connection = None
        print("Disconnected from tissdb.")

    def fetch_market_data(self, symbol: str) -> dict:
        """
        Fetches market data for a given symbol.

        Args:
            symbol: The stock symbol to fetch data for.

        Returns:
            A dictionary containing market data.
        """
        if not self._connection:
            raise ConnectionError("Not connected to the database.")
        print(f"Fetching market data for {symbol}...")
        # Placeholder for actual data fetching logic
        query_url = f"{self._connection['base_url']}/{self._connection['db_name']}/_query"
        payload = json.dumps({
            "query": "SELECT symbol, price, volume FROM market_data WHERE symbol = ? LIMIT 1",
            "params": [symbol],
        }).encode("utf-8")
        req = urllib.request.Request(
            query_url,
            data=payload,
            headers={
                "Content-Type": "application/json",
                "Authorization": f"Bearer {self._connection['token']}",
            },
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=10) as resp:
            rows = json.loads(resp.read().decode("utf-8"))
        if not rows:
            raise LookupError(f"No market data found for symbol '{symbol}'")
        row = rows[0]
        return {
            "symbol": row.get("symbol", symbol),
            "price": float(row.get("price", 0.0)),
            "volume": int(row.get("volume", 0)),
        }
