# ASSFB ATM & Digital Banking Simulation

A college-project demo with HTML, CSS and JavaScript frontend, a C HTTP backend and SQLite database (`backend/assfb.db`). Theme: red and black. Currency: Indian Rupees (INR / ₹).

## Features
### Account Holder
- Account holder login (`10010001` / `1234`, `10010002` / `2222`)
- Cash Withdrawal & Cash Deposit
- Fund Transfer between ASSFB accounts with live beneficiary verification
- Balance Enquiry with live SQLite refresh
- Mini Statement (Last 5 transactions + downloadable statement)
- Download Receipt (latest transaction & per-transaction `.txt` receipt)
- Account Details (account number, holder name, type, opening date, address, phone, email, DOB)
- Change ATM PIN
- Date-wise Transaction History (filter by single date, date range, or Today)
- Update Contact Details (mobile number & email)

### Administrator
- Separate administrator login (`admin` / `9999`)
- View all registered account holders (account numbers, names, addresses, phones, emails, DOBs, account types, balances) with search
- Edit all customer profile details & change/reset customer PINs
- Open new bank accounts (Savings, Current, or Student, with optional initial deposit)
- Edit admin name, address, position/designation, bank name, **Admin Login ID**, and **Admin PIN**
- Add additional administrators so multiple admins share full Admin Portal access
- SQLite persistence in `backend/assfb.db`

## Demo credentials
| Portal | Login ID | PIN |
|---|---|---|
| Account holder | `10010001` | `1234` |
| Account holder | `10010002` | `2222` |
| Admin | `admin` | `9999` |

The database (`backend/assfb.db`) is created automatically the first time the backend runs. Demo accounts are inserted only if they do not already exist.

## Run on Windows (VS Code)

### 1. Compile the C backend
The official SQLite3 amalgamation (`sqlite3.c` and `sqlite3.h`) is bundled in `backend/`, so no external SQLite SDK install is required.
In the terminal:

```bash
cd backend
clang server.c sqlite3.c -O2 -o assfb_server.exe -lws2_32
```
*(Or with MinGW-w64 GCC: `gcc server.c sqlite3.c -O2 -o assfb_server.exe -lws2_32`)*

### 2. Start the backend
```bash
.\assfb_server.exe
```
You should see:
`ASSFB server running at http://localhost:8080`

Keep this terminal open while using the website.

### 3. Open the frontend
You can open **`http://localhost:8080`** directly in your browser (served by the C backend), or open `frontend/index.html` directly / via VS Code **Live Server** (which communicates with `http://localhost:8080/api`).

## Linux build
```bash
cd backend
gcc server.c sqlite3.c -O2 -o assfb_server -lpthread -ldl -lm
./assfb_server
```

## Important academic-demo limitations
This is a learning project, **not a real banking system**. It is not safe for real customer data or real money. The sample uses plain demo PINs, permissive local CORS, and a minimal HTTP server without TLS, session tokens, production-grade authentication, rate limiting, or robust JSON parsing. Do not expose it to the public internet. For a production system, use HTTPS, securely salted password hashing, authenticated sessions, authorization checks on every request, input validation, audit logging, and a professionally reviewed backend.

## Project structure
```text
ASSFB-ATM-Banking-System/
├── frontend/
│   ├── index.html
│   ├── style.css
│   └── app.js
├── backend/
│   ├── server.c
│   ├── sqlite3.c
│   ├── sqlite3.h
│   └── assfb.db
└── README.md
```
