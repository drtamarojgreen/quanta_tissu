"""
Interface for the tisslm trading signal model.
"""

import json
import os
from . import patterns


class TissLMInterface:
    """
    A class to interact with the tisslm model to get trading signals.
    """

    def __init__(self, model_path: str):
        """
        Initializes the language model interface.

        Args:
            model_path: The path to the tisslm model.
        """
        self._model_path = model_path
        self._model = None
        print(f"TissLMInterface initialized with model path: {model_path}")

    def load_model(self):
        """
        Loads the tisslm model.
        """
        print(f"Loading model from {self._model_path}...")
        # Placeholder for actual model loading logic
        model_config = {
            "model_path": self._model_path,
            "buy_rsi_threshold": 30.0,
            "sell_rsi_threshold": 70.0,
            "short_window": 5,
            "long_window": 10,
            "min_volume": 1000,
        }
        if self._model_path and os.path.isfile(self._model_path):
            with open(self._model_path, "r", encoding="utf-8") as fh:
                loaded = json.load(fh)
                if isinstance(loaded, dict):
                    model_config.update(loaded)
        self._model = model_config
        print("Model loaded.")

    def get_trading_signal(self, market_data: dict) -> str:
        """
        Gets a trading signal based on the provided market data.

        Args:
            market_data: A dictionary containing market data.

        Returns:
            A trading signal ('BUY', 'SELL', 'HOLD').
        """
        if not self._model:
            raise RuntimeError("Model is not loaded.")
        print(f"Getting trading signal for data: {market_data}")
        # Placeholder for actual signal generation logic
        history = market_data.get("history")
        if isinstance(history, list) and len(history) >= self._model["long_window"] + 1:
            closes = [float(p["close"]) if isinstance(p, dict) else float(p) for p in history]
            ma_signal = patterns.moving_average_crossover(
                closes,
                short_window=int(self._model["short_window"]),
                long_window=int(self._model["long_window"]),
            )
            if ma_signal in ("BUY", "SELL"):
                return ma_signal
            rsi_signal = patterns.relative_strength_index(closes)
            if rsi_signal == "OVERSOLD":
                return "BUY"
            if rsi_signal == "OVERBOUGHT":
                return "SELL"
            return "HOLD"

        price = float(market_data.get("price", 0.0))
        prev_price = float(market_data.get("prev_price", price))
        volume = int(market_data.get("volume", 0))
        if volume < int(self._model["min_volume"]) or price <= 0.0:
            return "HOLD"
        if price > prev_price:
            return "BUY"
        if price < prev_price:
            return "SELL"
        return "HOLD"
