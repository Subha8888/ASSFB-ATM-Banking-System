# ASSFB ATM & Digital Banking Simulation

A college-project demo with HTML, CSS and JavaScript frontend, a C HTTP backend and SQLite database. Theme: red and black. Currency: Indian Rupees (INR / ₹).

## Features
- Account holder login
- Balance enquiry
- Cash deposit and withdrawal
- Fund transfer between demo ASSFB accounts
- Transaction history
- Separate administrator login
- Admin can view all customer profile details: account number, name, address, phone, email, date of birth, account type and balance
- Admin can edit customer name, address, phone, email, date of birth, account type and (optionally) PIN
- Admin can open new Savings, Current or Student accounts
- Admin can edit administrator name, address, designation/position and bank name
- SQLite persistence in `backend/assfb.db`

## Demo credentials
| Portal | Login ID | PIN |
|---|---|---|
| Account holder | `10010001` | `1234` |
| Account holder | `10010002` | `2222` |
| Admin | `admin` | `9999` |

The database is created automatically the first time the backend runs. Demo accounts are inserted only if they do not already exist.

## Run on Windows (VS Code)

### 1. Install requirements
- Install **Visual Studio Code**
- Install **MinGW-w64 GCC** and make sure `gcc` is available in the VS Code terminal
- Install the SQLite development library (header `sqlite3.h` and library `sqlite3`). If using MSYS2, open the UCRT64 terminal and install the GCC toolchain and SQLite development package:
  `pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-sqlite3`

### 2. Compile the C backend
Open the project folder in VS Code. In the terminal, run:

```bash
cd backend
gcc server.c -o assfb_server.exe -lsqlite3 -lws2_32
```

If your compiler cannot find `sqlite3.h` or `-lsqlite3`, install the SQLite development package for the same compiler environment and reopen the terminal.

### 3. Start the backend
```bash
.\assfb_server.exe
```
You should see:
`ASSFB server running at http://localhost:8080`

Keep this terminal open while using the website.

### 4. Open the frontend
Open `frontend/index.html` in your browser. If you use the VS Code Live Server extension, right-click `index.html` → **Open with Live Server**.

The frontend calls the C backend at `http://localhost:8080`.

## Linux build
Install the SQLite development package (for example `libsqlite3-dev`) and GCC, then:

```bash
cd backend
gcc server.c -o assfb_server -lsqlite3
./assfb_server
```

## Important academic-demo limitations
This is a learning project, **not a real banking system**. It is not safe for real customer data or real money. The sample uses plain demo PINs, permissive local CORS, and a minimal HTTP server without TLS, session tokens, production-grade authentication, rate limiting, or robust JSON parsing. Do not expose it to the public internet. For a production system, use HTTPS, securely salted password hashing, authenticated sessions, authorization checks on every request, input validation, audit logging, and a professionally reviewed backend.

## Project structure
```text
ASSFB_ATM_Banking_System/
├── frontend/
│   ├── index.html
│   ├── style.css
│   └── app.js
├── backend/
│   └── server.c
└── README.md
```
