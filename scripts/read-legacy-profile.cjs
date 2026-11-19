const { app, BrowserWindow } = require('electron')
const fs = require('node:fs')
const path = require('node:path')

app.setPath('userData', process.env.FOCUSINTERVAL_LEGACY_COPY)
app.commandLine.appendSwitch('disable-background-networking')
app.commandLine.appendSwitch('disable-component-update')
app.disableHardwareAcceleration()

app.whenReady().then(async () => {
  const window = new BrowserWindow({ show: false, webPreferences: { sandbox: true } })
  await window.loadFile(path.join(__dirname, 'blank.html'))
  const settings = await window.webContents.executeJavaScript(
    'localStorage.getItem("time-management-config")'
  )
  if (typeof settings !== 'string') {
    app.exit(2)
    return
  }
  fs.writeFileSync(process.env.FOCUSINTERVAL_LEGACY_RESULT, settings, 'utf8')
  app.exit(0)
}).catch(() => app.exit(1))
