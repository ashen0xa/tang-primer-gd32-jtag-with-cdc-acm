// Digital loopback through the actual EG4 pads. Top module loopback.
module loopback(input wire uart_rx, output wire uart_tx);
    assign uart_tx = uart_rx;
endmodule
